#include "Spouses.h"
#include "Courtship.h"
#include "Divorce.h"
#include "Native.h"
#include "Papyrus.h"

namespace MM
{
	using Home = Forms::Home;

	namespace
	{
		constexpr std::int32_t kSandboxPriority = 60;
		constexpr std::int32_t kSleepPriority = 61;
		constexpr float kLoversComfortRange = 2500.0f;

		std::atomic<bool>          g_inGameFlag{ false };
		std::atomic<std::uint64_t> g_loadGen{ 0 };
	}

	namespace Native
	{
		void EvaluateSoon(RE::FormID a_ref)
		{
			Util::Later(300ms, [a_ref]() {
				if (auto* a = RE::TESForm::LookupByID<RE::Actor>(a_ref)) a->EvaluatePackage(true, false);
			});
		}
	}

	// ------------------------------------------------------------------ helpers

	namespace Util
	{
		bool          IsInGame() { return g_inGameFlag.load(std::memory_order_relaxed); }
		void          SetInGame(bool a_v) { g_inGameFlag.store(a_v, std::memory_order_relaxed); }
		std::uint64_t LoadGeneration() { return g_loadGen.load(std::memory_order_relaxed); }
		void          BumpLoadGeneration() { g_loadGen.fetch_add(1, std::memory_order_relaxed); }

		void Task(std::function<void()> a_fn) { SKSE::GetTaskInterface()->AddTask(std::move(a_fn)); }

		void Later(std::chrono::milliseconds a_delay, std::function<void()> a_fn)
		{
			const auto gen = LoadGeneration();
			std::thread([a_delay, gen, fn = std::move(a_fn)]() mutable {
				std::this_thread::sleep_for(a_delay);
				Task([gen, fn = std::move(fn)]() mutable {
					if (!IsInGame() || LoadGeneration() != gen) return;
					fn();
				});
			}).detach();
		}

		// Casts a horizontal wall-clearance ray and a downward floor/terrain ray using Havok
		// (falling back to TES::GetLandHeight outdoors) so venue markers and summoned NPCs
		// do not clip into walls, slopes, or uneven terrain.
		RE::NiPoint3 SnapToGround(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_origin, const RE::NiPoint3& a_target)
		{
			RE::NiPoint3 pos = a_target;
			if (auto* world = a_cell ? a_cell->GetbhkWorld() : nullptr) {
				RE::BSReadLockGuard lock(world->worldLock);
				const float scale = RE::bhkWorld::GetWorldScale();
				const auto filter = static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);

				// Horizontal wall/altar guard at both knee height (+35) and waist height (+60)
				// so waist-high tables/healing altars stop the ray instead of snapping markers on top of them.
				const RE::NiPoint3 hDelta{ a_target.x - a_origin.x, a_target.y - a_origin.y, 0.0f };
				const float hLen = hDelta.Length();
				if (hLen > 10.0f) {
					float bestFrac = 1.0f;
					for (float zOff : { 35.0f, 60.0f }) {
						const RE::NiPoint3 hFrom{ a_origin.x, a_origin.y, a_origin.z + zOff };
						const RE::NiPoint3 hTo{ a_target.x, a_target.y, a_origin.z + zOff };
						RE::bhkPickData pick;
						pick.rayInput.from = hFrom * scale;
						pick.rayInput.to = hTo * scale;
						pick.rayInput.filterInfo = filter;
						pick.ray = (hTo - hFrom) * scale;
						if (world->PickObject(pick) && pick.rayOutput.HasHit() && pick.rayOutput.hitFraction < 0.95f) {
							bestFrac = std::min(bestFrac, pick.rayOutput.hitFraction);
						}
					}
					if (bestFrac < 0.95f) {
						const float safeFrac = std::max(0.0f, bestFrac - (40.0f / hLen));
						pos.x = a_origin.x + hDelta.x * safeFrac;
						pos.y = a_origin.y + hDelta.y * safeFrac;
					}
				}

				// Upward ceiling guard so low-ceiling interiors/basements never snap markers to an upper floor.
				const bool isInterior = a_cell && a_cell->IsInteriorCell();
				float topZ = a_origin.z + (isInterior ? 110.0f : 180.0f);
				const float probeStartZ = a_origin.z + 45.0f;
				if (topZ > probeStartZ) {
					const RE::NiPoint3 cFrom{ pos.x, pos.y, probeStartZ };
					const RE::NiPoint3 cTo{ pos.x, pos.y, topZ };
					RE::bhkPickData cPick;
					cPick.rayInput.from = cFrom * scale;
					cPick.rayInput.to = cTo * scale;
					cPick.rayInput.filterInfo = filter;
					cPick.ray = (cTo - cFrom) * scale;
					if (world->PickObject(cPick) && cPick.rayOutput.HasHit()) {
						const float ceilZ = probeStartZ + (topZ - probeStartZ) * cPick.rayOutput.hitFraction;
						topZ = std::max(probeStartZ, ceilZ - 15.0f);
					}
				}

				// Downward floor/terrain snap.
				const float botZ = a_origin.z - (isInterior ? 220.0f : 400.0f);
				const RE::NiPoint3 vFrom{ pos.x, pos.y, topZ };
				const RE::NiPoint3 vTo{ pos.x, pos.y, botZ };
				RE::bhkPickData vPick;
				vPick.rayInput.from = vFrom * scale;
				vPick.rayInput.to = vTo * scale;
				vPick.rayInput.filterInfo = filter;
				vPick.ray = (vTo - vFrom) * scale;
				if (world->PickObject(vPick) && vPick.rayOutput.HasHit()) {
					pos.z = topZ + (botZ - topZ) * vPick.rayOutput.hitFraction;
					return pos;
				}
			}

			// Fallback for exterior cells where Havok hasn't hit anything.
			if (!a_cell || !a_cell->IsInteriorCell()) {
				if (auto* tes = RE::TES::GetSingleton()) {
					float landZ = 0.0f;
					if (tes->GetLandHeight(pos, landZ) && std::abs(landZ - a_origin.z) <= 500.0f) {
						pos.z = landZ;
						return pos;
					}
				}
			}
			pos.z = a_origin.z;
			return pos;
		}

		void FinishDeferredMove(RE::FormID a_id, RE::NiPoint3 a_pos, float a_rotZ, int a_triesLeft)
		{
			Later(150ms, [a_id, a_pos, a_rotZ, a_triesLeft]() {
				auto* act = RE::TESForm::LookupByID<RE::Actor>(a_id);
				if (!act) return;
				if (!act->Is3DLoaded() && a_triesLeft > 1) {
					FinishDeferredMove(a_id, a_pos, a_rotZ, a_triesLeft - 1);
					return;
				}
				act->SetPosition(a_pos, true);
				act->SetRotationZ(a_rotZ);
				act->EvaluatePackage(true, false);
			});
		}

		bool MoveActorNearPlayer(RE::Actor* a_actor)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!a_actor || a_actor->IsDead() || !player) return false;
			const float a = player->GetAngleZ();
			const float rotZ = a + RE::NI_PI;
			const RE::NiPoint3 fwd{ std::sin(a), std::cos(a), 0.0f };
			const RE::NiPoint3 desired = player->GetPosition() + fwd * 110.0f;
			const RE::NiPoint3 snapped = SnapToGround(player->GetParentCell(), player->GetPosition(), desired);
			const bool loaded = a_actor->GetParentCell() == player->GetParentCell() && a_actor->Is3DLoaded();
			a_actor->MoveTo(player);
			if (loaded) {
				a_actor->SetPosition(snapped, true);
				a_actor->SetRotationZ(rotZ);
				a_actor->EvaluatePackage(true, false);
				Native::EvaluateSoon(a_actor->GetFormID());
			} else {
				FinishDeferredMove(a_actor->GetFormID(), snapped, rotZ, 4);
			}
			return true;
		}

		// TESQuest::IsRunning() in this CommonLib revision is also true for stopped
		// quests; the kEnabled flag is what the engine uses.
		bool Running(const RE::TESQuest* a_quest) { return a_quest && a_quest->IsEnabled(); }

		void StartQuest(RE::TESQuest* a_quest)
		{
			if (!a_quest || Running(a_quest)) return;
			if (!a_quest->Start()) Papyrus::CallMethod(a_quest, "Quest", "Start");  // story-manager quests
		}

		void StopAndReset(RE::TESQuest* a_quest)
		{
			if (!a_quest) return;
			if (Running(a_quest)) a_quest->Stop();
			a_quest->Reset();
		}

		RE::BGSRefAlias* FindRefAlias(RE::TESQuest* a_quest, std::string_view a_name)
		{
			if (!a_quest) return nullptr;
			for (auto* base : a_quest->aliases) {
				if (!base || base->GetVMTypeID() != RE::BGSRefAlias::VMTYPEID) continue;
				if (_stricmp(base->aliasName.c_str(), std::string(a_name).c_str()) == 0) return static_cast<RE::BGSRefAlias*>(base);
			}
			return nullptr;
		}

		RE::Actor* FinSpouse(RE::TESQuest* a_fin)
		{
			if (!Running(a_fin)) return nullptr;
			auto* alias = FindRefAlias(a_fin, "LoveInterest");
			auto* a = alias ? alias->GetActorReference() : nullptr;
			return a && !a->IsPlayerRef() && !a->IsDead() ? a : nullptr;
		}

		std::string RefLabel(RE::TESObjectREFR* a_ref)
		{
			if (!a_ref) return "<empty>";
			const char* n = a_ref->GetDisplayFullName();
			return fmt::format("{} [{:08X}]", n && *n ? n : "?", a_ref->GetFormID());
		}

		void DumpQuest(RE::TESQuest* a_quest, const char* a_label)
		{
			if (!a_quest) {
				logger::info("  {}: NOT FOUND", a_label);
				return;
			}
			auto* file = a_quest->GetFile();
			logger::info("  {} [{:08X}] from {}: enabled={} stage={} flags=0x{:04X}", a_label, a_quest->GetFormID(),
				file ? file->GetFilename() : "?"sv, a_quest->IsEnabled(), a_quest->GetCurrentStageID(),
				static_cast<std::uint32_t>(a_quest->data.flags.underlying()));
			for (auto* base : a_quest->aliases) {
				if (!base || base->GetVMTypeID() != RE::BGSRefAlias::VMTYPEID) continue;
				logger::info("    alias {} '{}': {}", base->aliasID, base->aliasName.c_str(), RefLabel(static_cast<RE::BGSRefAlias*>(base)->GetReference()));
			}
		}

		std::int32_t FactionRank(RE::Actor* a_actor, RE::TESFaction* a_faction)
		{
			return a_actor && a_faction ? a_actor->GetFactionRank(a_faction, false) : -2;
		}

		void SetRank(RE::Actor* a_actor, RE::TESFaction* a_faction, std::int8_t a_rank)
		{
			if (!a_actor || !a_faction) return;
			const auto cur = FactionRank(a_actor, a_faction);
			if (a_rank < 0 && cur < 0) return;  // not a member either way
			if (cur == a_rank) return;
			Native::SetFactionRank(a_actor, a_faction, a_rank);
		}

		std::int32_t ItemCount(RE::TESObjectREFR* a_ref, RE::TESBoundObject* a_obj)
		{
			if (!a_ref || !a_obj) return 0;
			auto counts = a_ref->GetInventoryCounts([a_obj](RE::TESBoundObject& o) { return &o == a_obj; });
			auto it = counts.find(a_obj);
			return it != counts.end() ? it->second : 0;
		}

		void SetRelationshipRank(RE::Actor* a_actor, std::int32_t a_rank)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!a_actor || !player) return;
			Papyrus::CallMethod(a_actor, "Actor", "SetRelationshipRank", static_cast<RE::Actor*>(player), a_rank);
		}

		RE::Actor* CrosshairActor()
		{
			auto* pick = RE::CrosshairPickData::GetSingleton();
			auto ref = pick ? pick->targetActor.get() : RE::NiPointer<RE::TESObjectREFR>{};
			if (!ref && pick) ref = pick->target.get();
			return ref ? ref->As<RE::Actor>() : nullptr;
		}

		bool PlayerBusy()
		{
			auto* ui = RE::UI::GetSingleton();
			if (!ui) return true;
			return ui->GameIsPaused() || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME);
		}

		void WriteString(SKSE::SerializationInterface* a_intfc, const std::string& a_s)
		{
			const auto len = static_cast<std::uint16_t>(std::min<std::size_t>(a_s.size(), 0xFFFF));
			a_intfc->WriteRecordData(len);
			if (len) a_intfc->WriteRecordData(a_s.data(), len);
		}

		std::string ReadString(SKSE::SerializationInterface* a_intfc)
		{
			std::uint16_t len = 0;
			a_intfc->ReadRecordData(len);
			std::string s(len, '\0');
			if (len) a_intfc->ReadRecordData(s.data(), len);
			return s;
		}
	}

	using namespace Util;

	namespace
	{
		// Reads Actor.GetRelationshipRank(player) and raises it to a minimum.
		class RaiseRankCallback : public RE::BSScript::IStackCallbackFunctor
		{
		public:
			RaiseRankCallback(RE::FormID a_ref, std::int32_t a_min) : ref_(a_ref), min_(a_min) {}
			void operator()(RE::BSScript::Variable a_result) override
			{
				const auto rank = a_result.IsInt() ? a_result.GetSInt() : 0;
				if (rank >= min_) return;
				logger::info("Relationship rank of {:08X} with the player is {}: raising it to {}", ref_, rank, min_);
				const auto ref = ref_;
				const auto min = min_;
				Task([ref, min]() { SetRelationshipRank(RE::TESForm::LookupByID<RE::Actor>(ref), min); });
			}
			void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

		private:
			RE::FormID   ref_;
			std::int32_t min_;
		};

		void RaiseRelationshipRank(RE::Actor* a_actor, std::int32_t a_min)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!a_actor || !player) return;
			RE::BSTSmartPointer<RE::BSScript::Object> obj;
			if (!Papyrus::GetObject(static_cast<RE::VMTypeID>(a_actor->GetFormType()), a_actor, "Actor", obj)) return;
			auto* args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(player));
			RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new RaiseRankCallback(a_actor->GetFormID(), a_min));
			Papyrus::VM()->DispatchMethodCall(obj, "GetRelationshipRank", args, cb);
		}

		Home HomeForTopic(std::string_view a_key)
		{
			auto ends = [&](std::string_view s) { return a_key.size() >= s.size() && a_key.substr(a_key.size() - s.size()) == s; };
			if (ends("Solitude")) return Home::kProudspire;
			if (ends("Windhelm")) return Home::kHjerim;
			if (ends("Markarth")) return Home::kVlindrel;
			if (ends("Riften")) return Home::kHoneyside;
			if (ends("Whiterun")) return Home::kBreezehome;
			return Home::kOwnHome;   // "SpouseHouse": their own house
		}
	}

	void Notify(const std::string& a_msg)
	{
		if (Config().notifications) RE::DebugNotification(a_msg.c_str());
		logger::info("{}", a_msg);
	}

	float GameDaysPassed()
	{
		auto* cal = RE::Calendar::GetSingleton();
		return cal ? cal->GetDaysPassed() : 0.0f;
	}

	// ------------------------------------------------------------------ Spouse

	RE::Actor* Spouse::Actor() const { return RE::TESForm::LookupByID<RE::Actor>(refID); }

	std::int32_t Spouse::PendingIncome() const
	{
		const auto& c = Config();
		if (!c.income || vanillaSpouse || c.incomePerDay <= 0) return 0;
		auto days = static_cast<std::int32_t>(std::floor(GameDaysPassed() - incomeFromDay));
		if (days <= 0) return 0;
		if (c.incomeMaxDays > 0) days = std::min(days, c.incomeMaxDays);
		return days * c.incomePerDay;
	}

	float Spouse::HoursUntilMeal() const
	{
		const float since = (GameDaysPassed() - lastMealDay) * 24.0f;
		return std::max(0.0f, Config().mealCooldownHours - since);
	}

	bool Spouse::MealReady() const
	{
		return Config().meals && !vanillaSpouse && HoursUntilMeal() <= 0.0f;
	}

	// ------------------------------------------------------------------ roster

	Spouses& Spouses::Get()
	{
		static Spouses s;
		return s;
	}

	Spouse* Spouses::Find(RE::FormID a_ref)
	{
		auto it = std::ranges::find_if(list_, [a_ref](const Spouse& s) { return s.refID == a_ref; });
		return it != list_.end() ? std::addressof(*it) : nullptr;
	}

	std::size_t Spouses::Count() const
	{
		std::scoped_lock l(lock_);
		return list_.size();
	}

	bool Spouses::IsSpouse(RE::FormID a_ref) const
	{
		std::scoped_lock l(lock_);
		return std::ranges::any_of(list_, [a_ref](const Spouse& s) { return s.refID == a_ref; });
	}

	std::vector<Spouse> Spouses::Snapshot() const
	{
		std::scoped_lock l(lock_);
		return list_;
	}

	std::vector<std::pair<RE::FormID, std::string>> Spouses::MarriageableSnapshot() const
	{
		std::scoped_lock l(lock_);
		return { marriageable_.begin(), marriageable_.end() };
	}

	Spouse& Spouses::Register(RE::Actor* a_actor, bool a_apply, std::int32_t a_arrangementGold)
	{
		Spouse s;
		s.refID = a_actor->GetFormID();
		s.name = a_actor->GetDisplayFullName();
		s.vanillaSpouse = a_actor == FinSpouse(Forms::Get().fin);
		s.home = s.vanillaSpouse ? Home::kVanilla : DetectHome(a_actor);
		s.marriedDay = GameDaysPassed();
		s.lastMealDay = s.marriedDay - 10.0f;
		s.incomeFromDay = s.marriedDay;
		s.wasProtected = a_actor->GetActorRuntimeData().boolFlags.all(RE::Actor::BOOL_FLAGS::kProtected);
		s.wasPotential = FactionRank(a_actor, Forms::Get().potentialMarriage) >= 0;
		s.arrangementGold = a_arrangementGold;
		list_.push_back(std::move(s));
		auto& added = list_.back();
		if (a_apply) Apply(added, true, true);
		Divorce::Get().OnRemarried(added.refID);
		Notify(fmt::format("{} is now your spouse ({} in total).", added.name, list_.size()));
		return added;
	}

	Spouse& Spouses::Marry(RE::Actor* a_actor, bool a_deferHome, std::int32_t a_arrangementGold)
	{
		std::scoped_lock l(lock_);
		auto& f = Forms::Get();
		auto* s = Find(a_actor->GetFormID());
		if (!s) s = &Register(a_actor, false, a_arrangementGold);
		else s->arrangementGold = a_arrangementGold;
		s->home = Home::kOwnHome;   // until they choose where to live (vanilla "where shall we live?" line)
		SetRank(a_actor, f.newlywedFaction, 0);
		SetRank(a_actor, f.askedFaction, -1);
		Apply(*s, true, !a_deferHome);
		Divorce::Get().OnRemarried(a_actor->GetFormID());
		return *s;
	}

	void Spouses::Apply(Spouse& a_s, bool a_newlyMarried, bool a_applyHome)
	{
		auto* actor = a_s.Actor();
		if (!actor) return;
		auto& f = Forms::Get();
		SetRank(actor, f.spouseFaction, 1);
		SetRank(actor, f.playerMarried, 0);
		SetRank(actor, f.playerBedOwnership, 0);
		if (a_newlyMarried) {
			SetRelationshipRank(actor, Config().spouseRelationshipRank);
		}
		if (a_applyHome) ApplyHome(a_s);
	}

	void Spouses::ClearHome(RE::Actor* a_actor, RE::TESPackage* a_keep1, RE::TESPackage* a_keep2)
	{
		if (!a_actor || !Papyrus::HasPapyrusUtil()) return;
		for (auto* pkg : Forms::AllHomePackages()) {
			if (pkg == a_keep1 || pkg == a_keep2) continue;
			Papyrus::CallStatic("ActorUtil", "RemovePackageOverride", a_actor, pkg);
		}
	}

	void Spouses::ClearSffSandboxIfUnmanaged(RE::Actor* a_actor)
	{
		if (!a_actor || !Papyrus::HasPapyrusUtil()) return;
		auto& f = Forms::Get();
		if (FactionRank(a_actor, f.sffManaged) >= 0) return;  // never remove SFF's wait package while managed
		if (auto* pkg = f.vanillaSandbox) {
			Papyrus::CallStatic("ActorUtil", "RemovePackageOverride", a_actor, pkg);
		}
	}

	void Spouses::ResolveSffHomeDecision(Spouse& a_s, RE::Actor* a_actor)
	{
		a_s.sffHomeCheckPending = false;
		a_s.sffCheckLoopActive = false;
		a_s.sffLoadedRetries = 0;
		a_s.sffLeftover = false;
		if (a_s.homeChosenAt < 0.0f || a_s.homeChosenAt < a_s.sffRecruitedAt) {
			a_s.homeFromSFF = true;
			ClearHome(a_actor);
			Native::EvaluateSoon(a_actor->GetFormID());
			logger::info("SFF home decision for {}: SFF wins (homeChosenAt={:.4f}, sffRecruitedAt={:.4f})",
				a_s.name, a_s.homeChosenAt, a_s.sffRecruitedAt);
			Notify(fmt::format("{} lives at the home Slop Follower Framework gave them.", a_s.name));
		} else {
			ClearSffSandboxIfUnmanaged(a_actor);
			a_s.homeFromSFF = false;
			ApplyHome(a_s);
			logger::info("SFF home decision for {}: SMM wins (homeChosenAt={:.4f} >= sffRecruitedAt={:.4f})",
				a_s.name, a_s.homeChosenAt, a_s.sffRecruitedAt);
			Notify(fmt::format("{} goes to their marriage home (chosen after the SFF one).", a_s.name));
		}
	}

	void Spouses::ScheduleSffHomeCheck(RE::FormID a_ref, int a_triesLeft)
	{
		Later(1000ms, [a_ref, a_triesLeft]() {
			Spouses::Get().RunSffHomeCheck(a_ref, a_triesLeft);
		});
	}

	void Spouses::RunSffHomeCheck(RE::FormID a_ref, int a_triesLeft)
	{
		std::scoped_lock l(lock_);
		auto* s = Find(a_ref);
		if (!s || !s->sffHomeCheckPending) return;
		if (!Config().homeLastChoiceWithSFF) {
			s->sffHomeCheckPending = false;
			s->sffCheckLoopActive = false;
			s->sffLoadedRetries = 0;
			return;
		}
		auto* actor = s->Actor();
		auto& f = Forms::Get();
		if (!actor || actor->IsDead() || FactionRank(actor, f.sffManaged) >= 0) {
			s->sffHomeCheckPending = false;
			s->sffCheckLoopActive = false;
			s->sffLoadedRetries = 0;
			return;
		}
		auto* curPkg = actor->GetCurrentPackage();
		if (f.vanillaSandbox && curPkg == f.vanillaSandbox) {
			logger::info("SFF home detected for {} (triesLeft={}, loaded={})", s->name, a_triesLeft, actor->Is3DLoaded());
			ResolveSffHomeDecision(*s, actor);
			return;
		}
		if (a_triesLeft == 10 || a_triesLeft == 1) {
			logger::info("SFF home check for {} (triesLeft={}): loaded={} curPkg={:08X}",
				s->name, a_triesLeft, actor->Is3DLoaded(), curPkg ? curPkg->GetFormID() : 0);
		}
		if (a_triesLeft > 1) {
			ScheduleSffHomeCheck(a_ref, a_triesLeft - 1);
		} else {
			s->sffCheckLoopActive = false;
			if (actor->Is3DLoaded()) {
				s->sffHomeCheckPending = false;
				s->sffLoadedRetries = 0;
			} else {
				s->sffLoadedRetries = 3;
			}
		}
	}

	void Spouses::ApplyHome(Spouse& a_s)
	{
		auto* actor = a_s.Actor();
		if (!actor) return;
		if (!Papyrus::HasPapyrusUtil()) {
			logger::warn("PapyrusUtil missing: can't set a home for {}", a_s.name);
			return;
		}
		if (a_s.homeFromSFF && Config().homeLastChoiceWithSFF) {
			ClearHome(actor);
			Native::EvaluateSoon(actor->GetFormID());
			return;
		}
		auto& f = Forms::Get();
		RE::TESPackage* keep1 = nullptr;
		RE::TESPackage* keep2 = nullptr;
		if (a_s.home == Home::kStayHere) {
			keep1 = f.stayHere;
		} else if (const auto* h = f.GetHome(a_s.home)) {
			keep1 = h->sleep;
			keep2 = h->sandbox;
		}
		// Exclude the target home's packages from removal so an async RemovePackageOverride
		// can never execute after AddPackageOverride and strip the newly assigned home.
		ClearHome(actor, keep1, keep2);
		if (a_s.home == Home::kStayHere) {
			if (f.stayHere) Papyrus::CallStatic("ActorUtil", "AddPackageOverride", actor, f.stayHere, kSandboxPriority, 0);
		} else if (const auto* h = f.GetHome(a_s.home)) {
			if (h->sleep) Papyrus::CallStatic("ActorUtil", "AddPackageOverride", actor, h->sleep, kSleepPriority, 0);
			if (h->sandbox) Papyrus::CallStatic("ActorUtil", "AddPackageOverride", actor, h->sandbox, kSandboxPriority, 0);
			if (!h->sandbox) logger::warn("No package for home {} ({}), using normal AI", Forms::HomeName(a_s.home), a_s.name);
		}
		Native::EvaluateSoon(actor->GetFormID());
	}

	void Spouses::ApplyHomeFor(RE::FormID a_ref)
	{
		std::scoped_lock l(lock_);
		if (auto* s = Find(a_ref)) ApplyHome(*s);
	}

	Home Spouses::DetectHome(RE::Actor* a_actor) const
	{
		if (!a_actor) return Home::kOwnHome;
		auto& f = Forms::Get();
		for (auto* loc = a_actor->GetCurrentLocation(); loc; loc = loc->parentLoc) {
			for (std::int32_t i = 1; i < static_cast<std::int32_t>(Home::kTotal); ++i) {
				if (f.homes[static_cast<std::size_t>(i)].location == loc) return static_cast<Home>(i);
			}
		}
		return Home::kOwnHome;
	}

	void Spouses::RefreshHouseAvailability()
	{
		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		const bool onlyOwned = Config().onlyOwnedHouses;
		for (std::int32_t i = 0; i < static_cast<std::int32_t>(Home::kTotal); ++i) {
			const auto hEnum = static_cast<Home>(i);
			bool avail = false;
			if (hEnum == Home::kOwnHome || hEnum == Home::kStayHere) {
				avail = true;
			} else if (hEnum != Home::kVanilla) {
				const auto* h = f.GetHome(hEnum);
				if (h && h->sandbox) {
					avail = !onlyOwned || !h->key || (player && ItemCount(player, h->key) > 0);
				}
			}
			houseAvail_[static_cast<std::size_t>(i)] = avail;
		}
	}

	bool Spouses::HouseAvailable(Home a_home) const
	{
		const auto i = static_cast<std::int32_t>(a_home);
		if (i < 0 || i >= static_cast<std::int32_t>(Home::kTotal)) return false;
		std::scoped_lock l(lock_);
		return houseAvail_[static_cast<std::size_t>(i)];
	}

	void Spouses::SetHome(RE::FormID a_ref, Home a_home)
	{
		{
			std::scoped_lock l(lock_);
			auto* s = Find(a_ref);
			if (!s) return;
			if (a_home == Home::kVanilla && !s->vanillaSpouse) a_home = Home::kOwnHome;
			s->home = a_home;
			s->homeChosenAt = GameDaysPassed();
			s->homeFromSFF = false;
			s->sffLeftover = false;
			s->sffHomeCheckPending = false;
			s->sffCheckLoopActive = false;
			s->sffLoadedRetries = 0;
			if (Config().homeLastChoiceWithSFF) ClearSffSandboxIfUnmanaged(s->Actor());
			ApplyHome(*s);
			Notify(fmt::format("{} will live at: {}", s->name, Forms::HomeName(a_home)));
		}
		Courtship::Get().OnReceptionSpouseMoved(a_ref);
	}

	bool Spouses::Summon(RE::FormID a_ref)
	{
		std::scoped_lock l(lock_);
		auto* s = Find(a_ref);
		auto* actor = s ? s->Actor() : nullptr;
		if (!s || !actor || actor->IsDead()) {
			Notify(s ? fmt::format("{} could not be found.", s->name) : std::string("Spouse could not be found."));
			return false;
		}
		if (!MoveActorNearPlayer(actor)) return false;
		Notify(fmt::format("Summoned {}.", s->name));
		return true;
	}

	bool Spouses::TeleportTo(RE::FormID a_ref)
	{
		std::scoped_lock l(lock_);
		auto* s = Find(a_ref);
		auto* actor = s ? s->Actor() : nullptr;
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!s || !actor || actor->IsDead() || !player) {
			Notify(s ? fmt::format("{} could not be found.", s->name) : std::string("Spouse could not be found."));
			return false;
		}
		if (actor->GetParentCell() || actor->GetWorldspace()) {
			player->MoveTo(actor);
		} else {
			Papyrus::CallMethod(player, "ObjectReference", "MoveTo", static_cast<RE::TESObjectREFR*>(actor), 0.0f, 0.0f, 0.0f, true);
		}
		Notify(fmt::format("Teleporting to {}.", s->name));
		return true;
	}

	void Spouses::SendToMarriageHome(RE::FormID a_ref)
	{
		std::scoped_lock l(lock_);
		auto* s = Find(a_ref);
		auto* actor = s ? s->Actor() : nullptr;
		if (!actor) return;
		ClearSffSandboxIfUnmanaged(actor);
		s->homeChosenAt = GameDaysPassed();
		s->homeFromSFF = false;
		s->sffLeftover = false;
		s->sffHomeCheckPending = false;
		s->sffCheckLoopActive = false;
		s->sffLoadedRetries = 0;
		ApplyHome(*s);
		Notify(fmt::format("{} is going back to: {}", s->name, Forms::HomeName(s->home)));
	}

	void Spouses::ImportVanillaSpouse()
	{
		auto* finActor = FinSpouse(Forms::Get().fin);
		for (auto& s : list_) {
			const bool v = finActor && s.refID == finActor->GetFormID();
			if (!v && s.home == Home::kVanilla) {
				s.home = DetectHome(s.Actor());
				ApplyHome(s);
			}
			s.vanillaSpouse = v;
		}
		if (finActor && !Find(finActor->GetFormID())) {
			logger::info("Vanilla spouse found: {}", RefLabel(finActor));
			Register(finActor, true, Courtship::Get().TakeVanillaArrangementGold());
		}
	}

	// ------------------------------------------------------------------ tick

	void Spouses::TickSpouse(Spouse& a_s, RE::Actor* a_actor)
	{
		auto& f = Forms::Get();
		const auto& c = Config();
		auto* player = RE::PlayerCharacter::GetSingleton();

		if (const char* n = a_actor->GetDisplayFullName(); n && *n) a_s.name = n;
		a_s.loaded = a_actor->Is3DLoaded();
		a_s.distance = a_s.loaded && player ? player->GetPosition().GetDistance(a_actor->GetPosition()) : 0.0f;
		auto* loc = a_actor->GetCurrentLocation();
		a_s.location = loc && loc->GetFullName() ? loc->GetFullName() : "";
		a_s.newlywed = FactionRank(a_actor, f.newlywedFaction) >= 0;

		SetRank(a_actor, f.spouseFaction, 1);
		SetRank(a_actor, f.playerMarried, 0);

		if (c.incomeOnlyInPlayerHouse && !Forms::IsPlayerHouse(a_s.home)) {
			a_s.incomeFromDay = GameDaysPassed();  // nothing accrues while they live elsewhere
		}
		SetRank(a_actor, f.mealReadyFaction, static_cast<std::int8_t>(a_s.MealReady() ? 0 : -1));
		SetRank(a_actor, f.incomeReadyFaction, static_cast<std::int8_t>(a_s.PendingIncome() > 0 ? 0 : -1));

		// Slop Follower Framework: while SFF manages them, its own protection setting decides;
		// when SFF dismisses them, either resolve last-chosen home or warn about SFF's leftover.
		const bool managed = FactionRank(a_actor, f.sffManaged) >= 0;
		if (!a_s.sffManaged && managed) {
			a_s.sffRecruitedAt = GameDaysPassed();
			a_s.sffHomeCheckPending = false;
			a_s.sffCheckLoopActive = false;
			a_s.sffLoadedRetries = 0;
			logger::info("{} joined Slop Follower Framework (sffRecruitedAt={:.4f})", a_s.name, a_s.sffRecruitedAt);
		} else if (a_s.sffManaged && !managed) {
			logger::info("{} left Slop Follower Framework", a_s.name);
			if (c.homeLastChoiceWithSFF) {
				a_s.sffHomeCheckPending = true;
				a_s.sffCheckLoopActive = true;
				a_s.sffLoadedRetries = 0;
				ScheduleSffHomeCheck(a_s.refID, 10);
			} else {
				a_s.sffLeftover = true;
			}
		}
		a_s.sffManaged = managed;
		if (managed) a_s.sffLeftover = false;
		if (!c.homeLastChoiceWithSFF) {
			a_s.sffHomeCheckPending = false;
			a_s.sffCheckLoopActive = false;
			a_s.sffLoadedRetries = 0;
		} else if (!managed && a_s.sffHomeCheckPending && !a_s.sffCheckLoopActive && a_s.loaded) {
			auto* curPkg = a_actor->GetCurrentPackage();
			logger::info("SFF home 3D-loaded retry for {} (retriesLeft={}): curPkg={:08X}",
				a_s.name, a_s.sffLoadedRetries, curPkg ? curPkg->GetFormID() : 0);
			if (f.vanillaSandbox && curPkg == f.vanillaSandbox) {
				ResolveSffHomeDecision(a_s, a_actor);
			} else if (--a_s.sffLoadedRetries <= 0) {
				a_s.sffHomeCheckPending = false;
				a_s.sffLoadedRetries = 0;
			}
		}

		if (!managed) {
			auto& flags = a_actor->GetActorRuntimeData().boolFlags;
			if (c.protectSpouses && !flags.all(RE::Actor::BOOL_FLAGS::kProtected)) {
				flags.set(RE::Actor::BOOL_FLAGS::kProtected);
			} else if (!c.protectSpouses && !a_s.wasProtected && flags.all(RE::Actor::BOOL_FLAGS::kProtected)) {
				flags.reset(RE::Actor::BOOL_FLAGS::kProtected);
			}
		}

		// JaySerpa's "Amulets of Mara" (SPID) puts amulets on marriage candidates;
		// a spouse shouldn't keep advertising.
		if (c.removeMaraAmuletFromSpouses && a_s.loaded && f.amuletOfMara) {
			if (a_actor->GetWornArmor(f.amuletOfMara->GetFormID())) {
				if (auto* em = RE::ActorEquipManager::GetSingleton()) em->UnequipObject(a_actor, f.amuletOfMara);
				a_actor->RemoveItem(f.amuletOfMara, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
				logger::info("Removed Amulet of Mara from spouse {}", a_s.name);
			}
		}
	}

	void Spouses::Update()
	{
		std::scoped_lock l(lock_);
		RefreshHouseAvailability();
		ImportVanillaSpouse();
		std::erase_if(list_, [](const Spouse& s) {
			auto* a = s.Actor();
			if (!a || !a->IsDead()) return false;
			logger::info("Spouse {} has died; removed", s.name);
			return true;
		});
		for (auto& s : list_) {
			if (auto* a = s.Actor()) TickSpouse(s, a);
		}
		static int tick = 0;
		if (++tick % 10 == 0) ReapplyCandidates(false);
	}

	void Spouses::LogDiagnostics()
	{
		auto& f = Forms::Get();
		logger::info("---- marriage state ----");
		DumpQuest(f.marriage, "RelationshipMarriage");
		DumpQuest(f.wedding, "RelationshipMarriageWedding");
		DumpQuest(f.fin, "RelationshipMarriageFIN");
		DumpQuest(f.courtQuest, "SMMCourt");
		DumpQuest(f.weddingQuest, "SMMWed");
		logger::info("  roster: {} spouse(s), plugin loaded {}, PapyrusUtil {}, SFF {}", list_.size(), f.pluginLoaded,
			Papyrus::HasPapyrusUtil(), f.sffManaged != nullptr);
		for (auto& s : list_) logger::info("    {} [{:08X}] home={} vanilla={}", s.name, s.refID, Forms::HomeName(s.home), s.vanillaSpouse);
		logger::info("------------------------");
	}

	void Spouses::ScanMarriedFaction()
	{
		// Spouses carry PlayerMarriedFaction or this mod's spouse faction on their reference.
		auto& f = Forms::Get();
		if (!f.playerMarried) return;
		std::vector<RE::Actor*> found;
		{
			auto [map, lock] = RE::TESForm::GetAllForms();
			RE::BSReadLockGuard guard{ lock.get() };
			if (map) {
				for (auto& [id, form] : *map) {
					auto* a = form ? form->As<RE::Actor>() : nullptr;
					if (!a || a->IsPlayerRef() || a->IsDead() || a->IsChild()) continue;
					if (a->GetFactionRank(f.playerMarried, false) >= 0 || (f.spouseFaction && a->GetFactionRank(f.spouseFaction, false) >= 0)) {
						found.push_back(a);
					}
				}
			}
		}
		for (auto* a : found) {
			if (Find(a->GetFormID())) continue;
			logger::info("Found spouse by faction: {}", RefLabel(a));
			Register(a);
		}
	}

	void Spouses::ReapplyAll()
	{
		std::scoped_lock l(lock_);
		RefreshHouseAvailability();
		ScanMarriedFaction();
		ImportVanillaSpouse();
		auto& f = Forms::Get();
		for (auto& s : list_) {
			auto* actor = s.Actor();
			s.sffManaged = actor && FactionRank(actor, f.sffManaged) >= 0;
			Apply(s, false);
			if (Config().homeLastChoiceWithSFF && f.sffManaged && f.vanillaSandbox &&
				actor && !actor->IsDead() && !s.sffManaged && !s.homeFromSFF &&
				actor->GetCurrentPackage() == f.vanillaSandbox) {
				logger::info("SFF home detected on load for {}", s.name);
				ResolveSffHomeDecision(s, actor);
			}
		}
		ReapplyCandidates(true);
		LogDiagnostics();
		logger::info("Reapplied {} spouses", list_.size());
	}

	// ------------------------------------------------------------------ events

	void Spouses::OnDeath(RE::Actor* a_actor)
	{
		std::scoped_lock l(lock_);
		auto* s = a_actor ? Find(a_actor->GetFormID()) : nullptr;
		if (!s) return;
		Notify(fmt::format("Your spouse {} has died.", s->name));
		std::erase_if(list_, [id = a_actor->GetFormID()](const Spouse& x) { return x.refID == id; });
	}

	void Spouses::OnSleepStop()
	{
		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!Config().loversComfort || !f.loversComfort || !player) return;
		std::scoped_lock l(lock_);
		for (auto& s : list_) {
			auto* a = s.Actor();
			if (!a || s.vanillaSpouse || !a->Is3DLoaded() || a->GetParentCell() != player->GetParentCell()) continue;
			if (player->GetPosition().GetDistance(a->GetPosition()) > kLoversComfortRange) continue;
			if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
				caster->CastSpellImmediate(f.loversComfort, false, player, 1.0f, false, 0.0f, nullptr);
				logger::info("Lover's Comfort from {}", s.name);
			}
			break;
		}
	}

	void Spouses::OnSpouseTopic(RE::Actor* a_speaker, std::string_view a_key)
	{
		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!a_speaker || !player) return;
		std::scoped_lock l(lock_);
		auto* s = Find(a_speaker->GetFormID());
		if (!s) return;

		if (a_key.starts_with("FIN_Wed") || a_key.starts_with("FIN_Move")) {
			SetRank(a_speaker, f.newlywedFaction, -1);
			s->home = HomeForTopic(a_key);
			s->homeChosenAt = GameDaysPassed();
			s->homeFromSFF = false;
			s->sffLeftover = false;
			s->sffHomeCheckPending = false;
			s->sffCheckLoopActive = false;
			s->sffLoadedRetries = 0;
			if (Config().homeLastChoiceWithSFF) ClearSffSandboxIfUnmanaged(a_speaker);
			ApplyHome(*s);
			Notify(fmt::format("{} will live at: {}", s->name, Forms::HomeName(s->home)));
			Courtship::Get().OnReceptionSpouseMoved(a_speaker->GetFormID());
		} else if (a_key == "FIN_Cooking") {
			if (s->MealReady() && f.meal) {
				player->AddObjectToContainer(f.meal, nullptr, 1, nullptr);
				Native::PlayFormSound(Native::kBowlUpSound);
				s->lastMealDay = GameDaysPassed();
				SetRank(a_speaker, f.mealReadyFaction, -1);
				Notify(fmt::format("{} gave you a Homecooked Meal.", s->name));
			} else {
				logger::warn("FIN_Cooking triggered for {} but meal not added (MealReady={}, mealForm={})",
					s->name, s->MealReady(), f.meal != nullptr);
			}
		} else if (a_key == "FIN_Store") {
			const auto gold = s->PendingIncome();
			if (gold > 0 && f.gold) {
				player->AddObjectToContainer(f.gold, nullptr, gold, nullptr);
				Native::PlayFormSound(Native::kGoldUpSound);
				s->incomeFromDay = GameDaysPassed();
				SetRank(a_speaker, f.incomeReadyFaction, -1);
				Notify(fmt::format("{} gave you {} gold.", s->name, gold));
			}
		}
	}

	// ------------------------------------------------------------------ actions

	bool Spouses::Divorce(RE::FormID a_ref)
	{
		auto& f = Forms::Get();
		const auto& c = Config();
		std::scoped_lock l(lock_);
		auto* s = Find(a_ref);
		auto* actor = s ? s->Actor() : nullptr;
		if (!s) return false;

		const std::string name = s->name;
		const std::int32_t arrGold = s->arrangementGold;
		if (actor) {
			if (f.fin && FinSpouse(f.fin) == actor) {
				StopAndReset(f.fin);
				logger::info("Cleared the vanilla marriage quest for divorce from {}", name);
			}
			ClearHome(actor);
			if (f.bondOfMatrimony && ItemCount(actor, f.bondOfMatrimony) > 0) {
				if (actor->GetWornArmor(f.bondOfMatrimony->GetFormID())) {
					if (auto* em = RE::ActorEquipManager::GetSingleton()) em->UnequipObject(actor, f.bondOfMatrimony);
				}
				actor->RemoveItem(f.bondOfMatrimony, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
			}
			for (auto* fac : { f.spouseFaction, f.mealReadyFaction, f.incomeReadyFaction, f.newlywedFaction, f.vanillaSpouseFaction,
					 f.playerMarried, f.playerBedOwnership }) {
				SetRank(actor, fac, -1);
			}
			if (!s->sffManaged && !s->wasProtected) actor->GetActorRuntimeData().boolFlags.reset(RE::Actor::BOOL_FLAGS::kProtected);
			SetRelationshipRank(actor, c.divorceRelationshipRank);
			if (!c.divorceKeepMarriageable && !s->wasPotential) {
				SetRank(actor, f.potentialMarriage, -1);
				marriageable_.erase(a_ref);
			}
			Native::EvaluateSoon(actor->GetFormID());
		}
		Notify(fmt::format("You and {} are no longer married.", name));
		std::erase_if(list_, [a_ref](const Spouse& x) { return x.refID == a_ref; });
		if (actor) {
			Divorce::Get().OnDivorced(actor, name, arrGold);
		}
		return true;
	}

	bool Spouses::HandToVanilla(RE::FormID a_ref)
	{
		auto& f = Forms::Get();
		std::scoped_lock l(lock_);
		auto* s = Find(a_ref);
		auto* actor = s ? s->Actor() : nullptr;
		if (!actor || !f.fin) return false;
		if (FinSpouse(f.fin) == actor) {
			Notify(fmt::format("{} is already the vanilla spouse.", s->name));
			return true;
		}
		// Clear this mod's hold on them first: packages and factions (PlayerMarriedFaction stays).
		ClearHome(actor);
		for (auto* fac : { f.spouseFaction, f.mealReadyFaction, f.incomeReadyFaction, f.newlywedFaction }) SetRank(actor, fac, -1);
		const auto name = s->name;
		std::erase_if(list_, [a_ref](const Spouse& x) { return x.refID == a_ref; });

		StopAndReset(f.fin);
		StartQuest(f.fin);
		Later(1000ms, [a_ref]() {
			auto& f = Forms::Get();
			auto* a = RE::TESForm::LookupByID<RE::Actor>(a_ref);
			auto* alias = FindRefAlias(f.fin, "LoveInterest");
			if (a && alias) Papyrus::CallAliasMethod(alias, "ReferenceAlias", "ForceRefTo", static_cast<RE::TESObjectREFR*>(a));
		});
		Later(3000ms, [a_ref, name]() {
			auto& f = Forms::Get();
			auto* a = RE::TESForm::LookupByID<RE::Actor>(a_ref);
			const bool ok = a && FinSpouse(f.fin) == a;
			DumpQuest(f.fin, "RelationshipMarriageFIN after hand-over");
			Notify(ok ? fmt::format("{} is now your vanilla spouse. You can uninstall Slop Multiple Marriages.", name)
			          : fmt::format("The vanilla marriage quest did not take {} (it may not restart on this save). See the log.", name));
		});
		return true;
	}

	bool Spouses::MakeMarriageable(RE::Actor* a_actor, bool a_notify)
	{
		auto& f = Forms::Get();
		const auto& c = Config();
		if (!c.marryAnyone || !a_actor || a_actor->IsPlayerRef() || !f.potentialMarriage) return false;
		const std::string name = a_actor->GetDisplayFullName();
		if (a_actor->IsChild() || a_actor->IsDead()) {
			if (a_notify) Notify(fmt::format("{} can't be married.", name));
			return false;
		}
		if (Divorce::Get().IsBlockedExSpouse(a_actor->GetFormID())) {
			if (a_notify) Notify(fmt::format("{} refuses to remarry you after your defaulted annulment.", name));
			return false;
		}
		std::scoped_lock l(lock_);
		if (Find(a_actor->GetFormID())) {
			if (a_notify) Notify(fmt::format("{} is already your spouse.", name));
			return false;
		}
		const bool already = FactionRank(a_actor, f.potentialMarriage) >= 0 && FactionRank(a_actor, f.marriageExcluded) < 0;
		EnsureCandidate(a_actor, true);
		if (!already) marriageable_[a_actor->GetFormID()] = name;
		const auto id = a_actor->GetFormID();
		Later(3000ms, [id]() {
			auto& f = Forms::Get();
			if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id)) {
				logger::info("Candidate {}: marriage faction rank {}, excluded faction rank {}", RefLabel(a), FactionRank(a, f.potentialMarriage),
					FactionRank(a, f.marriageExcluded));
			}
		});
		if (a_notify) {
			Notify(already ? fmt::format("{} could already be married.", name)
			               : fmt::format("{} can now be courted. Wear an Amulet of Mara.", name));
		}
		return true;
	}

	// Puts a candidate in the vanilla marriage faction (and out of the excluded one) through both the
	// reference's faction data (takes effect at once) and Papyrus (the game's own path, saved with the game),
	// and raises the relationship to Friend if that setting is on.
	void Spouses::EnsureCandidate(RE::Actor* a_actor, bool a_full)
	{
		auto& f = Forms::Get();
		if (!a_actor || a_actor->IsDead() || !f.potentialMarriage) return;
		const bool lost = FactionRank(a_actor, f.potentialMarriage) < 0 || FactionRank(a_actor, f.marriageExcluded) >= 0;
		if (!lost && !a_full) return;
		if (lost && !a_full) logger::info("Candidate {} lost the marriage faction: adding it again", RefLabel(a_actor));
		Native::SetFactionRank(a_actor, f.potentialMarriage, 0);
		if (FactionRank(a_actor, f.marriageExcluded) >= 0) Native::SetFactionRank(a_actor, f.marriageExcluded, -1);
		Papyrus::CallMethod(a_actor, "Actor", "SetFactionRank", f.potentialMarriage, 0);
		if (f.marriageExcluded) Papyrus::CallMethod(a_actor, "Actor", "RemoveFromFaction", f.marriageExcluded);
		if (Config().marryAnyoneRaiseToFriend) RaiseRelationshipRank(a_actor, 1);
	}

	void Spouses::ReapplyCandidates(bool a_full)
	{
		for (auto& [id, name] : marriageable_) {
			if (Find(id)) continue;
			if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id)) EnsureCandidate(a, a_full);
		}
	}

	void Spouses::RemoveMarriageable(RE::FormID a_ref)
	{
		std::scoped_lock l(lock_);
		auto it = marriageable_.find(a_ref);
		if (it == marriageable_.end()) return;
		if (auto* a = RE::TESForm::LookupByID<RE::Actor>(a_ref); a && !Find(a_ref)) {
			SetRank(a, Forms::Get().potentialMarriage, -1);
		}
		Notify(fmt::format("{} is no longer a marriage candidate.", it->second));
		marriageable_.erase(it);
	}

	void Spouses::MakeMarriageableByID(RE::FormID a_ref)
	{
		auto* actor = a_ref ? RE::TESForm::LookupByID<RE::Actor>(a_ref) : nullptr;
		if (!actor) {
			Notify("That NPC is no longer available.");
			return;
		}
		MakeMarriageable(actor, true);
	}

	void Spouses::MarkCrosshairTarget()
	{
		auto* actor = CrosshairActor();
		if (!actor) {
			Notify("Look at an NPC first.");
			return;
		}
		MakeMarriageable(actor, true);
	}

	// ------------------------------------------------------------------ start over

	std::vector<RE::Actor*> Spouses::DetectAll()
	{
		auto& f = Forms::Get();
		std::vector<RE::Actor*> out;
		auto add = [&](RE::Actor* a) {
			if (a && !a->IsPlayerRef() && !a->IsDead() && std::ranges::find(out, a) == out.end()) out.push_back(a);
		};
		for (auto& s : list_) add(s.Actor());
		add(FinSpouse(f.fin));
		add(Courtship::Get().Fiance());
		{
			auto [map, lock] = RE::TESForm::GetAllForms();
			RE::BSReadLockGuard guard{ lock.get() };
			if (map) {
				for (auto& [id, form] : *map) {
					auto* a = form ? form->As<RE::Actor>() : nullptr;
					if (!a || a->IsPlayerRef() || a->IsDead() || a->IsChild()) continue;
					if (FactionRank(a, f.playerMarried) >= 0 || FactionRank(a, f.spouseFaction) >= 0 || FactionRank(a, f.fianceFaction) >= 0) add(a);
				}
			}
		}
		return out;
	}

	void Spouses::MarkAsSpouse(RE::FormID a_ref)
	{
		auto* actor = a_ref ? RE::TESForm::LookupByID<RE::Actor>(a_ref) : nullptr;
		if (!actor || actor->IsPlayerRef() || actor->IsDead() || actor->IsChild()) {
			Notify("That NPC can't be marked as a spouse.");
			return;
		}
		std::scoped_lock l(lock_);
		if (Find(actor->GetFormID())) {
			Notify(fmt::format("{} is already listed as your spouse.", actor->GetDisplayFullName()));
			return;
		}
		Register(actor);
		logger::info("Marked {} [{:08X}] as spouse by hand", actor->GetDisplayFullName(), actor->GetFormID());
	}

	void Spouses::PrepareRelease()
	{
		std::scoped_lock l(lock_);
		std::vector<std::string> names;
		for (auto* a : DetectAll()) names.emplace_back(a->GetDisplayFullName());
		pendingRelease_ = std::move(names);
	}

	void Spouses::CancelRelease()
	{
		std::scoped_lock l(lock_);
		pendingRelease_.reset();
	}

	std::optional<std::vector<std::string>> Spouses::PendingRelease() const
	{
		std::scoped_lock l(lock_);
		return pendingRelease_;
	}

	void Spouses::ReleaseActor(RE::Actor* a_actor, const Spouse* a_entry)
	{
		auto& f = Forms::Get();
		ClearHome(a_actor);
		for (auto* fac : { f.spouseFaction, f.mealReadyFaction, f.incomeReadyFaction, f.newlywedFaction, f.vanillaSpouseFaction,
				 f.fianceFaction, f.askedFaction, f.playerMarried, f.playerBedOwnership }) {
			SetRank(a_actor, fac, -1);
		}
		if (a_entry && !a_entry->wasProtected) a_actor->GetActorRuntimeData().boolFlags.reset(RE::Actor::BOOL_FLAGS::kProtected);
		SetRank(a_actor, f.potentialMarriage, 0);  // can be courted again
		SetRank(a_actor, f.marriageExcluded, -1);
		// Relationship rank is left as it is: no penalty.
		Native::EvaluateSoon(a_actor->GetFormID());
	}

	void Spouses::ReleaseAll()
	{
		auto& f = Forms::Get();
		std::vector<std::string> names;
		{
			std::scoped_lock l(lock_);
			pendingRelease_.reset();
			for (auto* a : DetectAll()) {
				ReleaseActor(a, Find(a->GetFormID()));
				names.emplace_back(a->GetDisplayFullName());
			}
			list_.clear();
			// The vanilla spouse (if any), courtship, wedding and break-up quests are cleared too.
			StopAndReset(f.fin);
			StopAndReset(f.wedding);
			StopAndReset(f.breakUp);
			StopAndReset(f.marriage);
			if (auto* player = RE::PlayerCharacter::GetSingleton(); player && f.playerMarried) {
				Papyrus::CallMethod(player, "Actor", "RemoveFromFaction", f.playerMarried);
			}
			Later(1000ms, []() {
				auto* q = Forms::Get().marriage;
				StartQuest(q);
				if (q && Running(q) && q->GetCurrentStageID() < 10) Papyrus::CallMethod(q, "Quest", "SetStage", 10);
			});
		}
		Courtship::Get().EndReception();
		Courtship::Get().ClearEngagement(false);
		Divorce::Get().ClearAll();
		std::string joined;
		for (auto& n : names) joined += (joined.empty() ? "" : ", ") + n;
		logger::info("Released {} spouse(s)/fiance(s): {}", names.size(), joined);
		Notify(names.empty() ? std::string("No spouses or engagements found.")
		                     : fmt::format("Released {}. You can court someone new.", joined));
	}

	// ------------------------------------------------------------------ serialization
	// v1 (0.2.x): ..., primary flag;  v2 (1.0): primary dropped, sffLeftover added;
	// v3 (2.1.0): homeChosenAt, sffRecruitedAt, homeFromSFF added.

	void Spouses::Save(SKSE::SerializationInterface* a_intfc) const
	{
		std::scoped_lock l(lock_);
		a_intfc->WriteRecordData(static_cast<std::uint32_t>(list_.size()));
		for (auto& s : list_) {
			a_intfc->WriteRecordData(s.refID);
			a_intfc->WriteRecordData(static_cast<std::int32_t>(s.home));
			a_intfc->WriteRecordData(s.marriedDay);
			a_intfc->WriteRecordData(s.lastMealDay);
			a_intfc->WriteRecordData(s.incomeFromDay);
			a_intfc->WriteRecordData(static_cast<std::uint8_t>(s.wasProtected));
			a_intfc->WriteRecordData(static_cast<std::uint8_t>(s.wasPotential));
			a_intfc->WriteRecordData(static_cast<std::uint8_t>(s.sffLeftover));
			a_intfc->WriteRecordData(s.homeChosenAt);
			a_intfc->WriteRecordData(s.sffRecruitedAt);
			a_intfc->WriteRecordData(static_cast<std::uint8_t>(s.homeFromSFF));
			a_intfc->WriteRecordData(s.arrangementGold);
			WriteString(a_intfc, s.name);
		}
		a_intfc->WriteRecordData(static_cast<std::uint32_t>(marriageable_.size()));
		for (auto& [id, name] : marriageable_) {
			a_intfc->WriteRecordData(id);
			WriteString(a_intfc, name);
		}
	}

	void Spouses::Load(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version)
	{
		std::scoped_lock l(lock_);
		list_.clear();
		marriageable_.clear();
		if (a_version != 1 && a_version != 2 && a_version != 3 && a_version != 4) {
			logger::warn("Unknown save record version {}", a_version);
			return;
		}
		std::uint32_t count = 0;
		a_intfc->ReadRecordData(count);
		for (std::uint32_t i = 0; i < count; ++i) {
			Spouse s;
			std::int32_t home = 0;
			std::uint8_t primary = 0, prot = 0, pot = 0, sff = 0, fromSff = 0;
			RE::FormID old = 0;
			a_intfc->ReadRecordData(old);
			a_intfc->ReadRecordData(home);
			if (a_version == 1) a_intfc->ReadRecordData(primary);
			a_intfc->ReadRecordData(s.marriedDay);
			a_intfc->ReadRecordData(s.lastMealDay);
			a_intfc->ReadRecordData(s.incomeFromDay);
			a_intfc->ReadRecordData(prot);
			a_intfc->ReadRecordData(pot);
			if (a_version >= 2) a_intfc->ReadRecordData(sff);
			if (a_version >= 3) {
				a_intfc->ReadRecordData(s.homeChosenAt);
				a_intfc->ReadRecordData(s.sffRecruitedAt);
				a_intfc->ReadRecordData(fromSff);
			}
			if (a_version >= 4) {
				a_intfc->ReadRecordData(s.arrangementGold);
			}
			s.name = ReadString(a_intfc);
			s.home = static_cast<Home>(std::clamp(home, -1, static_cast<std::int32_t>(Home::kTotal) - 1));
			s.wasProtected = prot != 0;
			s.wasPotential = pot != 0;
			s.sffLeftover = sff != 0;
			s.homeFromSFF = fromSff != 0;
			if (a_intfc->ResolveFormID(old, s.refID)) {
				list_.push_back(std::move(s));
			} else {
				logger::warn("Spouse {} ({:08X}) no longer exists", s.name, old);
			}
		}
		if (a_version == 1) {
			std::uint16_t knowStage = 0;   // 0.2.x: vanilla courtship knowledge stage, no longer used
			a_intfc->ReadRecordData(knowStage);
		}
		std::uint32_t mcount = 0;
		a_intfc->ReadRecordData(mcount);
		for (std::uint32_t i = 0; i < mcount; ++i) {
			RE::FormID old = 0, id = 0;
			a_intfc->ReadRecordData(old);
			auto name = ReadString(a_intfc);
			if (a_intfc->ResolveFormID(old, id)) marriageable_[id] = std::move(name);
		}
		logger::info("Loaded {} spouses, {} marriage candidates", list_.size(), marriageable_.size());
	}

	void Spouses::Revert()
	{
		std::scoped_lock l(lock_);
		list_.clear();
		marriageable_.clear();
		pendingRelease_.reset();
	}
}
