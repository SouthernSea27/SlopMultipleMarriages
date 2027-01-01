#include "Courtship.h"
#include "Config.h"
#include "Divorce.h"
#include "Forms.h"
#include "Guests.h"
#include "Native.h"
#include "Papyrus.h"
#include "Spouses.h"

#include "DialogueMap.inl"

namespace MM
{
	using namespace Util;
	using DialogueMap::Topic;

	namespace
	{
		constexpr std::int32_t kPricePerSpouse = 1000;
		constexpr float kStartDistance = 2500.0f;     // player this close to an interior venue (or preview range outdoors)
		constexpr float kOutdoorStartDistance = 7500.0f; // outdoors: gather as soon as the venue area is loaded from afar
		constexpr float kLeaveDistance = 6000.0f;     // player this far away (interior): the wedding is put off
		constexpr float kOutdoorLeaveDistance = 9000.0f; // player this far away (exterior): the wedding is put off
		constexpr float kAltarStartDist = 320.0f;     // player close enough to the altar to begin the ceremony
		constexpr float kSettleMaxWait = 20.0f;       // max seconds to wait at the altar for principals/guests to settle
		constexpr float kInPlace = 150.0f;            // fiancé / officiant at their marker
		constexpr float kGuestArrived = 800.0f;       // guest near their side of the venue
		constexpr float kSeatRadius = 1500.0f;
		constexpr float kGuestSitRadius = 450.0f;     // matches SMMGuestSitA/B package radius
		constexpr float kMaxGroundHeightDelta = 40.0f;
		constexpr float kMaxWaitOutsideHeightDelta = 200.0f;
		constexpr std::uint32_t kInvalidSlot = 0xFFFFFFFFu;
		constexpr std::size_t kMaxGuests = 6 + Forms::Alias::GuestCount;

		RE::Actor* Ref(RE::FormID a_id) { return a_id ? RE::TESForm::LookupByID<RE::Actor>(a_id) : nullptr; }

		RE::TESObjectREFR* OccupiedFurniture(RE::Actor* a_actor)
		{
			if (!a_actor) return nullptr;
			auto* proc = a_actor->GetActorRuntimeData().currentProcess;
			auto* mh = proc ? proc->middleHigh : nullptr;
			if (!mh || !mh->occupiedFurniture) return nullptr;
			return mh->occupiedFurniture.get().get();
		}

		RE::FormID OccupiedFurnitureBaseID(RE::Actor* a_actor)
		{
			auto* furn = OccupiedFurniture(a_actor);
			auto* base = furn ? furn->GetBaseObject() : nullptr;
			return base ? base->GetFormID() : 0;
		}

		bool IsSeatedOnValidSeat(RE::Actor* a_actor)
		{
			if (!a_actor) return false;
			auto* st = a_actor->AsActorState();
			if (!st || st->GetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal) return false;
			const auto baseID = OccupiedFurnitureBaseID(a_actor);
			if (baseID && Forms::IsPrayerMarker(baseID)) return false;
			return true;
		}

		bool IsActiveFollower(RE::Actor* a_actor)
		{
			if (!a_actor || a_actor->IsPlayerRef()) return false;
			auto& f = Forms::Get();
			auto* currentFollower = RE::TESForm::LookupByID<RE::TESFaction>(Forms::Vanilla::CurrentFollowerFaction);
			return (currentFollower && FactionRank(a_actor, currentFollower) >= 0) ||
			       (f.sffManaged && FactionRank(a_actor, f.sffManaged) >= 0);
		}

		RE::Actor* CurrentDialogueSpeaker()
		{
			if (auto* ui = RE::UI::GetSingleton(); ui && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) {
				if (auto* mtm = RE::MenuTopicManager::GetSingleton()) {
					if (auto sp = mtm->speaker.get()) return sp->As<RE::Actor>();
				}
			}
			return nullptr;
		}

		void SetGlobal(RE::TESGlobal* a_g, float a_v)
		{
			if (a_g) a_g->value = a_v;
		}

		// Distance when both are in the same interior cell or the same worldspace, else "far".
		float Dist(RE::TESObjectREFR* a, RE::TESObjectREFR* b)
		{
			if (!a || !b) return 1e9f;
			auto* ca = a->GetParentCell();
			auto* cb = b->GetParentCell();
			if (!ca || !cb) return 1e9f;
			const bool sameSpace = ca == cb || (!ca->IsInteriorCell() && !cb->IsInteriorCell() && a->GetWorldspace() == b->GetWorldspace());
			return sameSpace ? a->GetPosition().GetDistance(b->GetPosition()) : 1e9f;
		}

		struct EntryDoorInfo
		{
			RE::TESObjectREFR* interiorDoor{ nullptr };
			RE::TESObjectREFR* exteriorDoor{ nullptr };
			bool               locked{ false };
			RE::TESKey*        key{ nullptr };
		};

		struct VenueAccessInfo
		{
			bool                       isInterior{ false };
			bool                       isPublic{ true };
			RE::TESForm*               owner{ nullptr };
			bool                       isPlayerHouse{ false };
			std::vector<EntryDoorInfo> exteriorDoors;
			std::vector<EntryDoorInfo> allCheckedDoors;
			std::size_t                lockedCount{ 0 };
			std::size_t                keyDoorCount{ 0 };
		};

		void CheckDoorLock(RE::TESObjectREFR* a_door, bool& a_locked, RE::TESKey*& a_key)
		{
			if (!a_door) return;
			if (auto* lk = a_door->GetLock()) {
				if (lk->IsLocked()) a_locked = true;
				if (lk->key && !a_key) a_key = lk->key;
			}
		}

		// Shared load-door traversal (ExtraTeleport -> linkedDoor) used by both "Wait outside"
		// and late-guest accessibility checks. Follows through a second interior cell if the
		// venue interior does not lead directly to an exterior (guarded against cycles).
		VenueAccessInfo InspectVenueAccess(RE::TESObjectCELL* a_cell)
		{
			VenueAccessInfo info;
			if (!a_cell || !a_cell->IsInteriorCell()) return info;

			info.isInterior = true;
			info.isPublic = a_cell->cellFlags.all(RE::TESObjectCELL::Flag::kPublicArea);
			info.owner = a_cell->GetOwner();
			if (auto* loc = a_cell->GetLocation()) {
				info.isPlayerHouse = loc->HasKeywordString("LocTypePlayerHouse");
			}

			std::unordered_set<RE::TESObjectCELL*> visited;
			visited.insert(a_cell);
			std::vector<RE::TESObjectCELL*> frontier{ a_cell };
			constexpr int kMaxDepth = 2; // depth 0 = venue cell, depth 1 = adjacent interior cell

			for (int depth = 0; depth < kMaxDepth && !frontier.empty(); ++depth) {
				std::vector<RE::TESObjectCELL*> nextFrontier;
				for (auto* cell : frontier) {
					if (!cell) continue;
					cell->ForEachReference([&](RE::TESObjectREFR* r) {
						if (!r || r->IsDisabled()) return RE::BSContainer::ForEachResult::kContinue;
						auto* xtel = r->extraList.GetByType<RE::ExtraTeleport>();
						if (!xtel || !xtel->teleportData) return RE::BSContainer::ForEachResult::kContinue;
						auto linked = xtel->teleportData->linkedDoor.get();
						if (!linked) return RE::BSContainer::ForEachResult::kContinue;
						auto* destCell = linked->GetParentCell();
						if (destCell == cell) return RE::BSContainer::ForEachResult::kContinue;

						EntryDoorInfo ed;
						ed.interiorDoor = r;
						ed.exteriorDoor = linked.get();
						CheckDoorLock(r, ed.locked, ed.key);
						CheckDoorLock(linked.get(), ed.locked, ed.key);

						info.allCheckedDoors.push_back(ed);
						if (!destCell || !destCell->IsInteriorCell()) {
							info.exteriorDoors.push_back(ed);
						} else if (depth + 1 < kMaxDepth && visited.insert(destCell).second) {
							nextFrontier.push_back(destCell);
						}
						return RE::BSContainer::ForEachResult::kContinue;
					});
				}
				if (!info.exteriorDoors.empty()) break;
				frontier = std::move(nextFrontier);
			}

			const auto& countDoors = info.exteriorDoors.empty() ? info.allCheckedDoors : info.exteriorDoors;
			for (const auto& d : countDoors) {
				if (d.locked) ++info.lockedCount;
				if (d.key) ++info.keyDoorCount;
			}
			return info;
		}

		RE::BGSRefAlias* AliasByID(RE::TESQuest* a_q, std::uint32_t a_id)
		{
			if (!a_q) return nullptr;
			for (auto* base : a_q->aliases) {
				if (base && base->aliasID == a_id && base->GetVMTypeID() == RE::BGSRefAlias::VMTYPEID) return static_cast<RE::BGSRefAlias*>(base);
			}
			return nullptr;
		}

		void Force(std::uint32_t a_alias, RE::TESObjectREFR* a_ref)
		{
			auto* q = Forms::Get().weddingQuest;
			auto* alias = AliasByID(q, a_alias);
			if (!alias || !a_ref) {
				logger::warn("Wedding quest: alias {} not filled ({})", a_alias, alias ? "no reference" : "alias missing");
				return;
			}
			Papyrus::CallAliasMethod(alias, "ReferenceAlias", "ForceRefTo", a_ref);
		}

		void ClearAlias(std::uint32_t a_alias)
		{
			if (auto* alias = AliasByID(Forms::Get().weddingQuest, a_alias)) Papyrus::CallAliasMethod(alias, "ReferenceAlias", "Clear");
		}

		void QuestStage(std::uint16_t a_stage)
		{
			if (auto* q = Forms::Get().weddingQuest) {
				const bool ok = Papyrus::CallMethod(q, "Quest", "SetStage", static_cast<std::int32_t>(a_stage));
				logger::info("Wedding quest: SetStage {} dispatched={}", a_stage, ok);
			}
		}

		void Objective(std::int32_t a_index, bool a_completed)
		{
			auto* q = Forms::Get().weddingQuest;
			if (!q) return;
			if (a_completed) Papyrus::CallMethod(q, "Quest", "SetObjectiveCompleted", a_index, true);
			else Papyrus::CallMethod(q, "Quest", "SetObjectiveDisplayed", a_index, true, false);
		}

		void StartWeddingQuest()
		{
			auto* q = Forms::Get().weddingQuest;
			if (!q) return;
			if (Running(q)) return;
			q->Reset();
			const bool dispatched = Papyrus::CallMethod(q, "Quest", "Start");
			logger::info("Wedding quest: Start dispatched={}", dispatched);
		}

		void StopWeddingQuest()
		{
			auto* q = Forms::Get().weddingQuest;
			if (!q || !Running(q)) return;
			Papyrus::CallMethod(q, "Quest", "Stop");
		}

		void Scene(const char* a_fn)
		{
			if (auto* s = Forms::Get().weddingScene) {
				const bool ok = Papyrus::CallMethod(s, "Scene", a_fn);
				logger::info("Wedding scene: {} dispatched={}", a_fn, ok);
			}
		}

		const DialogueMap::Entry* FindInfo(RE::FormID a_local)
		{
			for (auto& i : DialogueMap::kInfos) {
				if (i.local == a_local) return &i;
			}
			return nullptr;
		}

		RE::FormID g_lastVanillaSpouse = 0;
	}

	Courtship& Courtship::Get()
	{
		static Courtship c;
		return c;
	}

	RE::Actor* Courtship::Fiance() const
	{
		std::scoped_lock l(lock_);
		auto* a = Ref(fiance_);
		return a && !a->IsDead() ? a : nullptr;
	}

	RE::Actor* Courtship::Officiant() const
	{
		auto* a = officiant_ ? Ref(officiant_) : Forms::Maramal();
		return a && !a->IsDead() ? a : Forms::Maramal();
	}

	std::vector<Venue> Courtship::AllVenues() const
	{
		using namespace Forms::Vanilla;
		std::vector<Venue> out;
		out.push_back({ "Temple of Mara (Riften)", { AltarRef, PriestMarker, LoverMarker, PlayerSideMarker, LoverSideMarker, PlayerAltarMarker } });
		out.insert(out.end(), venues_.begin(), venues_.end());
		return out;
	}

	bool Courtship::ResolveVenue(int a_index, std::array<RE::TESObjectREFR*, 6>& a_out) const
	{
		const auto all = AllVenues();
		if (a_index < 0 || a_index >= static_cast<int>(all.size())) return false;
		for (std::size_t i = 0; i < 6; ++i) {
			a_out[i] = RE::TESForm::LookupByID<RE::TESObjectREFR>(all[static_cast<std::size_t>(a_index)].markers[i]);
			if (!a_out[i]) return false;
		}
		return true;
	}

	CourtshipStatus Courtship::Status() const
	{
		std::scoped_lock l(lock_);
		return cachedStatus_;
	}

	void Courtship::RefreshStatus()
	{
		CourtshipStatus st;
		auto& f = Forms::Get();
		if (auto* a = Fiance()) {
			st.fianceID = a->GetFormID();
			st.fiance = a->GetDisplayFullName();
		}
		if (auto* rs = Ref(receptionSpouse_)) st.receptionSpouse = rs->GetDisplayFullName();
		st.stage = static_cast<int>(stage_);
		st.ceremonyDay = ceremonyDay_;
		const auto all = AllVenues();
		for (auto& v : all) st.venues.push_back(v.name);
		st.plannedVenue = std::clamp(plannedVenue_, 0, static_cast<int>(all.size()) - 1);
		const int shown = stage_ >= Stage::kArranged ? venue_ : st.plannedVenue;
		if (shown >= 0 && shown < static_cast<int>(all.size())) st.venue = all[static_cast<std::size_t>(shown)].name;
		if (auto* o = Officiant()) st.officiant = o->GetDisplayFullName();
		st.officiantID = officiant_;
		st.officiantIsCustom = officiant_ != 0;
		st.maramalFound = Forms::Maramal() != nullptr;
		st.papyrusUtil = Papyrus::HasPapyrusUtil();
		auto* fin = FinSpouse(f.fin);
		if (fin) st.finSpouse = fin->GetDisplayFullName();
		const int rmStage = f.marriage && Running(f.marriage) ? f.marriage->GetCurrentStageID() : 0;
		st.vanillaEngaged = !fin && rmStage >= 20 && rmStage < 100;
		st.vanillaUsed = fin != nullptr || st.vanillaEngaged;
		st.vanillaAvailable = f.marriage && Running(f.marriage);
		st.spouseCount = static_cast<int>(Spouses::Get().Count());
		st.price = kPricePerSpouse * std::max(st.spouseCount, 1);
		st.permission = permission_;
		st.canRemarry = f.canRemarry && f.canRemarry->value > 0.5f;
		st.waited = waited_;
		st.guestsArrived = arrived_;
		st.guests = guestNames_;
		cachedStatus_ = std::move(st);
	}

	// ------------------------------------------------------------------ load

	bool Courtship::IsWeddingActive() const
	{
		std::scoped_lock l(lock_);
		return stage_ == Stage::kGathering || stage_ == Stage::kCeremony || stage_ == Stage::kReception;
	}

	void Courtship::OnDataLoaded() {}

	void Courtship::OnGameLoaded()
	{
		std::scoped_lock l(lock_);
		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (player && f.venuePower && !player->HasSpell(f.venuePower)) {
			player->AddSpell(f.venuePower);
			logger::info("Gave the player the Mark Wedding Venue power");
		}
		// a ceremony in progress never survives a load: back to "arranged"
		if (stage_ == Stage::kGathering || stage_ == Stage::kCeremony) {
			stage_ = Stage::kArranged;
			Scene("Stop");
			SetGlobal(f.wedPhase, 0.0f);
			ReleaseFollowerBehavior();
			ReleaseGuestPackages();
		} else if (stage_ == Stage::kReception) {
			EndReception();
		} else if (stage_ == Stage::kNone && f.weddingQuest && Running(f.weddingQuest)) {
			// e.g. save made during reception (saved as kNone while SMMWed was still running)
			logger::info("SMMWed still running with stage=kNone on load: cleaning up reception state");
			Scene("Stop");
			SetGlobal(f.wedPhase, 0.0f);
			QuestStage(Forms::Stage::Done);
			ReleaseFollowerBehavior();
			for (auto id : guests_) {
				Native::EvaluateSoon(id);
			}
			for (auto* base : f.weddingQuest->aliases) {
				if (!base || base->GetVMTypeID() != RE::BGSRefAlias::VMTYPEID) continue;
				auto* refAlias = static_cast<RE::BGSRefAlias*>(base);
				if (auto* actor = refAlias->GetActorReference()) {
					if (actor->IsPlayerRef()) continue;
					SetRank(actor, f.guestFaction, -1);
					SetRank(actor, f.fianceFaction, -1);
					Native::EvaluateSoon(actor->GetFormID());
				}
				Papyrus::CallAliasMethod(refAlias, "ReferenceAlias", "Clear");
			}
			ReleaseGuests();
			officiant_ = 0;
			Later(1000ms, []() { StopWeddingQuest(); });
		}
		if (Papyrus::HasPapyrusUtil()) {
			for (auto* pkg : { f.guestSitAPkg, f.guestSitBPkg, f.guestStandAPkg, f.guestStandBPkg, f.followerWaitPkg }) {
				if (pkg) Papyrus::CallStatic("ActorUtil", "RemoveAllPackageOverride", pkg);
			}
			logger::info("Cleared any leftover wedding follower package overrides");
		}
		if (stage_ >= Stage::kArranged && f.weddingQuest && Running(f.weddingQuest)) {
			// Rebuild guestSlots_ from the wedding quest's live aliases BEFORE stale-slot cleanup
			// so ApplyFollowerBehavior, ApplySeatLimit, and late-guest side matching know which
			// slots belong to invited guests. Never use 0 as a sentinel (slot 0 is the fiance).
			guestSlots_.assign(guests_.size(), kInvalidSlot);
			std::unordered_map<RE::FormID, std::uint32_t> actorToSlot;
			auto recordAliasSlot = [&](std::uint32_t a_aliasId) {
				if (auto* refAlias = AliasByID(f.weddingQuest, a_aliasId)) {
					if (auto* actor = refAlias->GetActorReference()) {
						actorToSlot.emplace(actor->GetFormID(), a_aliasId);
					}
				}
			};
			for (std::uint32_t id : Forms::Alias::WitnessA) recordAliasSlot(id);
			for (std::uint32_t id : Forms::Alias::WitnessB) recordAliasSlot(id);
			for (std::uint32_t id = Forms::Alias::GuestFirst; id < Forms::Alias::GuestFirst + Forms::Alias::GuestCount; ++id) {
				recordAliasSlot(id);
			}
			std::size_t rebuilt = 0;
			std::size_t missing = 0;
			for (std::size_t gi = 0; gi < guests_.size(); ++gi) {
				if (auto it = actorToSlot.find(guests_[gi]); it != actorToSlot.end()) {
					guestSlots_[gi] = it->second;
					++rebuilt;
				} else {
					++missing;
				}
			}
			if (rebuilt > 0 || missing > 0) {
				logger::info("Rebuilt guestSlots_ on load: {} matched, {} missing", rebuilt, missing);
			}

			const std::unordered_set<RE::FormID> invitedGuests(guests_.begin(), guests_.end());
			std::size_t cleared = 0;
			auto clearStale = [&](std::uint32_t a_aliasId, bool a_onlyIfNotInvited) {
				auto* refAlias = AliasByID(f.weddingQuest, a_aliasId);
				if (!refAlias) return;
				auto* actor = refAlias->GetActorReference();
				if (!actor) return;
				const auto id = actor->GetFormID();
				if (a_onlyIfNotInvited && invitedGuests.contains(id)) return;
				Papyrus::CallAliasMethod(refAlias, "ReferenceAlias", "Clear");
				if (!invitedGuests.contains(id)) SetRank(actor, f.guestFaction, -1);
				Native::EvaluateSoon(id);
				++cleared;
			};
			for (std::uint32_t id = Forms::Alias::GuestFirst; id < Forms::Alias::GuestFirst + Forms::Alias::GuestCount; ++id) {
				clearStale(id, true);
			}
			for (std::uint32_t id = Forms::Alias::FollowerWaitFirst; id < Forms::Alias::FollowerWaitFirst + Forms::Alias::FollowerWaitCount; ++id) {
				clearStale(id, false);
			}
			if (cleared > 0) {
				logger::info("Cleared {} stale follower wedding alias(es) on load", cleared);
			}
		}
		waited_ = 0.0f;
		altarWait_ = 0.0f;
		arrived_ = 0;
		settleNotified_ = false;
		gatheringCloseTriggered_ = false;
		missingPrincipalNotified_ = false;
		arrangedBlockLogged_ = false;
		debtHoldNotified_ = false;
		deferredPlace_.clear();
		strippedHomeSpouses_.clear();
		ClearPreviewOrbs();
		RetryPendingOrbCleanup();
		CleanupGroundMarkers(false);
		RetryPendingGroundCleanup();
		RestorePrayerMarkers();
		RetryPendingPrayerRestore();
		venueRealSeats_ = 0;
		guestLastPos_.clear();
		helpSitterState_.clear();
		sitterClock_ = 0.0f;
		ceremonySpouse_ = receptionSpouse_;
		if (stage_ != Stage::kNone && Fiance() && f.weddingQuest && !Running(f.weddingQuest)) {
			// engagement from an older version (or the quest was stopped): rebuild it
			logger::info("Engagement found but the wedding quest isn't running: starting it again");
			const auto keep = stage_;
			const auto keepGold = arrangementGold_;
			stage_ = Stage::kNone;
			Engage(Fiance(), true);
			arrangementGold_ = keepGold;
			if (keep >= Stage::kArranged) Later(2500ms, []() { Courtship::Get().Arrange(); });
		}
		SyncGlobals();
	}

	// ------------------------------------------------------------------ globals

	void Courtship::RefreshGlobals()
	{
		std::scoped_lock l(lock_);
		if (!Divorce::Get().HasOpenDebt()) {
			debtHoldNotified_ = false;
		}
		SyncGlobals();
	}

	std::int32_t Courtship::TakeVanillaArrangementGold()
	{
		std::scoped_lock l(lock_);
		const std::int32_t gold = vanillaArrangementGold_;
		vanillaArrangementGold_ = -1;
		return gold;
	}

	void Courtship::SyncGlobals()
	{
		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* fin = FinSpouse(f.fin);
		const int rmStage = f.marriage && Running(f.marriage) ? f.marriage->GetCurrentStageID() : 0;
		const bool vanillaEngaged = !fin && rmStage >= 20 && rmStage < 100;
		const bool vanillaUsed = fin != nullptr || vanillaEngaged;
		// If the vanilla courtship quest isn't running in this save (it won't start again), this mod's
		// courtship takes over, including the first marriage (free, like vanilla).
		const bool vanillaAvailable = f.marriage && Running(f.marriage);
		const bool modPath = vanillaUsed || !vanillaAvailable;
		const auto count = static_cast<int>(Spouses::Get().Count());
		const bool busy = vanillaEngaged || fiance_ != 0;
		const bool firstViaMod = modPath && count == 0;
		const bool openDebt = Divorce::Get().HasOpenDebt();
		SetGlobal(f.price, static_cast<float>(kPricePerSpouse * std::max(count, 1)));
		SetGlobal(f.canRemarry, !openDebt && modPath && !busy && !permission_ && count >= 1 ? 1.0f : 0.0f);
		SetGlobal(f.permission, !openDebt && (permission_ || firstViaMod) && !busy ? 1.0f : 0.0f);
		static int lastMode = -1;
		const int mode = vanillaAvailable ? 1 : 0;
		if (mode != lastMode) {
			lastMode = mode;
			logger::info("{}", vanillaAvailable ? "Vanilla courtship quest running: the first marriage is vanilla"
			                              : "Vanilla courtship quest NOT running in this save: this mod handles every marriage (the first one without a donation)");
		}
		SetGlobal(f.hasFiance, fiance_ ? 1.0f : 0.0f);
		SetGlobal(f.scheduled, stage_ >= Stage::kArranged ? 1.0f : 0.0f);
		const float wedPhase = (stage_ == Stage::kCeremony) ? 2.0f
			: (stage_ == Stage::kGathering || stage_ == Stage::kReception) ? 1.0f
			: 0.0f;
		SetGlobal(f.wedPhase, wedPhase);
		SetGlobal(f.enabled, 1.0f);

		using H = Forms::Home;
		constexpr H houses[] = { H::kBreezehome, H::kHoneyside, H::kProudspire, H::kVlindrel, H::kHjerim };
		for (std::size_t i = 0; i < f.ownHouse.size(); ++i) {
			auto* h = f.GetHome(houses[i]);
			SetGlobal(f.ownHouse[i], h && h->key && player && ItemCount(player, h->key) > 0 ? 1.0f : 0.0f);
		}

		const RE::FormID vs = fin ? fin->GetFormID() : 0;
		if (vs != g_lastVanillaSpouse) {
			if (auto* old = Ref(g_lastVanillaSpouse)) SetRank(old, f.vanillaSpouseFaction, -1);
			g_lastVanillaSpouse = vs;
		}
		if (fin) SetRank(fin, f.vanillaSpouseFaction, 0);
		RefreshStatus();
	}

	// ------------------------------------------------------------------ dialogue

	void Courtship::OnInfo(RE::Actor* a_speaker, RE::FormID a_local)
	{
		const auto* info = FindInfo(a_local);
		if (!info || !a_speaker) return;
		auto& f = Forms::Get();
		const auto key = DialogueMap::Name(info->topic);
		logger::info("Line {} ({:03X}) by {}", key, a_local, RefLabel(a_speaker));

		switch (info->topic) {
		case Topic::RM_Hello:
			if (a_speaker->GetFormID() != fiance_) SetRank(a_speaker, f.askedFaction, 0);
			break;
		case Topic::RM_CourtNo:
			SetRank(a_speaker, f.askedFaction, 0);
			break;
		case Topic::RM_CourtYes:
			Engage(a_speaker);
			break;
		case Topic::Remarry:
			PayPermission();
			break;
		case Topic::RM_TempleArrange:
			Arrange();
			break;
		case Topic::WED_VowsYes:
			FinishCeremony(true);
			break;
		case Topic::WED_VowsNo:
			FinishCeremony(false);
			break;
		case Topic::FIN_DivorceYes:
			Spouses::Get().Divorce(a_speaker->GetFormID());
			break;
		case Topic::FIN_Divorce:
		case Topic::FIN_DivorceNo:
			break;
		case Topic::PayAnnulment:
			Divorce::Get().OpenMaramalSettlement();
			break;
		case Topic::MessengerGreet:
			Divorce::Get().OnMessengerGreeted(a_speaker);
			break;
		default:
			if (std::string_view(key).starts_with("FIN_")) Spouses::Get().OnSpouseTopic(a_speaker, key);
			break;
		}
	}

	void Courtship::PayPermission()
	{
		std::scoped_lock l(lock_);
		if (Divorce::Get().HasOpenDebt()) {
			Notify(fmt::format("Cannot buy wedding permission. {}", Divorce::Get().DebtBlockSummary()));
			SyncGlobals();
			return;
		}
		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !f.gold || permission_) return;
		const int price = kPricePerSpouse * std::max(static_cast<int>(Spouses::Get().Count()), 1);
		player->RemoveItem(f.gold, price, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
		Native::PlayFormSound(Native::kGoldDownSound);
		permission_ = true;
		SyncGlobals();
		Divorce::Get().SyncGlobal();
		logger::info("Remarriage permission bought for {} gold", price);
		Notify(fmt::format("You donated {} gold to the Temple of Mara. You may propose to someone new.", price));
	}

	void Courtship::Engage(RE::Actor* a_actor, bool a_bypassDebtCheck)
	{
		std::scoped_lock l(lock_);
		auto& f = Forms::Get();
		if (!a_actor) return;
		if (!a_bypassDebtCheck && Divorce::Get().HasOpenDebt()) {
			Notify(fmt::format("Cannot propose right now. {}", Divorce::Get().DebtBlockSummary()));
			SyncGlobals();
			return;
		}
		if (fiance_ == a_actor->GetFormID() && stage_ >= Stage::kEngaged) return;
		if (fiance_ && fiance_ != a_actor->GetFormID() && Fiance()) return;
		fiance_ = a_actor->GetFormID();
		stage_ = Stage::kEngaged;
		permission_ = false;
		if (!a_bypassDebtCheck) {
			arrangementGold_ = -1;
		}
		guests_.clear();
		guestSlots_.clear();
		guestNames_.clear();
		followerSteered_.clear();
		followerSlots_.clear();
		SetRank(a_actor, f.fianceFaction, 0);
		SetRank(a_actor, f.askedFaction, -1);
		SyncGlobals();
		StartWeddingQuest();
		const auto id = fiance_;
		Later(1200ms, [id]() {
			auto& c = Courtship::Get();
			std::scoped_lock l(c.lock_);
			if (c.fiance_ != id || c.stage_ != Stage::kEngaged) return;
			auto* q = Forms::Get().weddingQuest;
			logger::info("Wedding quest running={} after start", Running(q));
			if (auto* a = Ref(id)) Force(Forms::Alias::Lover, a);
			if (auto* o = c.Officiant()) Force(Forms::Alias::Officiant, o);
			Objective(10, false);
		});
		Notify(fmt::format("You are engaged to {}. Arrange the wedding with Maramal in Riften, or in the wedding planner.", a_actor->GetDisplayFullName()));
	}

	// ------------------------------------------------------------------ planner

	void Courtship::SetPlannedVenue(int a_index)
	{
		std::scoped_lock l(lock_);
		plannedVenue_ = std::clamp(a_index, 0, static_cast<int>(venues_.size()));
	}

	void Courtship::SetOfficiant(RE::FormID a_ref)
	{
		std::scoped_lock l(lock_);
		if (stage_ >= Stage::kCeremony) {
			Notify("Cannot change the officiant once the ceremony has started.");
			return;
		}
		RE::Actor* nextOff = nullptr;
		if (a_ref == 0) {
			if (stage_ == Stage::kArranged || stage_ == Stage::kGathering) {
				auto* m = Forms::Maramal();
				if (!m || m->IsDead()) {
					Notify("Maramal is unavailable to lead the wedding.");
					return;
				}
				nextOff = m;
			} else {
				officiant_ = 0;
				RefreshStatus();
				return;
			}
		} else {
			auto* a = Ref(a_ref);
			if (!a || a->IsPlayerRef() || a->IsDead() || a->IsChild() || a->GetFormID() == fiance_) {
				Notify("That NPC can't officiate the wedding.");
				return;
			}
			nextOff = a;
		}

		auto* oldOff = Officiant();
		officiant_ = (a_ref == 0) ? 0 : nextOff->GetFormID();

		if (stage_ == Stage::kArranged || stage_ == Stage::kGathering) {
			auto& f = Forms::Get();
			const bool hasPU = Papyrus::HasPapyrusUtil();
			const auto nextID = nextOff->GetFormID();
			const auto oldID = (oldOff && oldOff != nextOff) ? oldOff->GetFormID() : 0u;

			if (oldID != 0) {
				deferredPlace_.erase(oldID);
			}

			// If the new officiant was on the guest list, remove them from guests first.
			if (auto it = std::ranges::find(guests_, nextID); it != guests_.end()) {
				const auto idx = static_cast<std::size_t>(std::distance(guests_.begin(), it));
				if (idx < guestSlots_.size() && guestSlots_[idx] != kInvalidSlot) {
					ClearAlias(guestSlots_[idx]);
				}
				if (hasPU) {
					for (auto* pkg : { f.guestSitAPkg, f.guestSitBPkg, f.guestStandAPkg, f.guestStandBPkg }) {
						if (pkg) Papyrus::CallStatic("ActorUtil", "RemovePackageOverride", nextOff, pkg);
					}
				}
				SetRank(nextOff, f.guestFaction, -1);
				guestSteered_.erase(nextID);
				deferredPlace_.erase(nextID);
				guestLastPos_.erase(nextID);
				guestStuckTicks_.erase(nextID);
				helpSitterState_.erase(nextID);
				guests_.erase(it);
				if (idx < guestSlots_.size()) guestSlots_.erase(guestSlots_.begin() + static_cast<std::ptrdiff_t>(idx));
				if (idx < guestNames_.size()) guestNames_.erase(guestNames_.begin() + static_cast<std::ptrdiff_t>(idx));
			}

			// If the new officiant was being steered as an active follower, release them first.
			if (auto it = std::ranges::find(followerSteered_, nextID); it != followerSteered_.end()) {
				const auto fi = static_cast<std::size_t>(std::distance(followerSteered_.begin(), it));
				const auto slot = fi < followerSlots_.size() ? followerSlots_[fi] : 0u;
				if (slot != 0) ClearAlias(slot);
				if (hasPU) {
					for (auto* pkg : { f.guestSitAPkg, f.guestSitBPkg, f.guestStandAPkg, f.guestStandBPkg, f.followerWaitPkg }) {
						if (pkg) Papyrus::CallStatic("ActorUtil", "RemovePackageOverride", nextOff, pkg);
					}
				}
				SetRank(nextOff, f.guestFaction, -1);
				deferredPlace_.erase(nextID);
				guestLastPos_.erase(nextID);
				guestStuckTicks_.erase(nextID);
				helpSitterState_.erase(nextID);
				followerSteered_.erase(it);
				if (fi < followerSlots_.size()) followerSlots_.erase(followerSlots_.begin() + static_cast<std::ptrdiff_t>(fi));
			}

			Force(Forms::Alias::Officiant, nextOff);

			if (stage_ == Stage::kGathering) {
				if (Spouses::Get().IsSpouse(nextID) && hasPU) {
					for (auto* pkg : Forms::AllHomePackages()) {
						Papyrus::CallStatic("ActorUtil", "RemovePackageOverride", nextOff, pkg);
					}
					strippedHomeSpouses_.insert(nextID);
				}
				altarWait_ = 0.0f;
				missingPrincipalNotified_ = false;
				settleNotified_ = false;
				officiantLastPos_ = {};
				officiantStuckTicks_ = 0;

				std::array<RE::TESObjectREFR*, 6> m{};
				const bool haveVenue = ResolveVenue(venue_, m);
				if (haveVenue) {
					if (nextOff->IsInCombat() || nextOff == CurrentDialogueSpeaker()) {
						deferredPlace_.insert(nextID);
					} else if (Dist(nextOff, m[1]) >= kInPlace) {
						nextOff->MoveTo(m[1]);
						nextOff->EvaluatePackage(true, false);
					} else {
						nextOff->EvaluatePackage(true, false);
					}
				}
				Native::EvaluateSoon(nextID);
				Later(1500ms, [nextID]() {
					if (auto* a = Ref(nextID); a && a->Is3DLoaded() && !a->IsDead()) {
						a->EvaluatePackage(true, false);
					}
				});

				// Handle the replaced officiant so they don't linger around the altar.
				if (oldOff && oldID != 0) {
					const bool oldAlive = !oldOff->IsDead() && !oldOff->IsDisabled();
					const bool waitOutsideFollower = oldAlive && Config().weddingFollowerBehavior == 2 && IsActiveFollower(oldOff);
					bool keptAsGuest = false;

					if (haveVenue && oldAlive && !waitOutsideFollower &&
						std::ranges::find(guests_, oldID) == guests_.end()) {
						std::unordered_set<std::uint32_t> usedSlots;
						for (auto s : guestSlots_) {
							if (s != kInvalidSlot) usedSlots.insert(s);
						}
						for (auto s : followerSlots_) {
							if (s != 0) usedSlots.insert(s);
						}
						auto slotOccupied = [&](std::uint32_t a_slot) {
							if (usedSlots.contains(a_slot)) return true;
							if (auto* refAlias = AliasByID(f.weddingQuest, a_slot)) {
								if (refAlias->GetActorReference() != nullptr) return true;
							}
							return false;
						};
						std::uint32_t freeSlot = kInvalidSlot;
						const std::uint32_t endSlot = Forms::Alias::GuestFirst + Forms::Alias::GuestCount;
						for (std::uint32_t s = Forms::Alias::GuestFirst; s < endSlot; ++s) {
							if (!slotOccupied(s)) { freeSlot = s; break; }
						}
						if (freeSlot == kInvalidSlot) {
							for (std::uint32_t s : Forms::Alias::WitnessA) {
								if (!slotOccupied(s)) { freeSlot = s; break; }
							}
						}
						if (freeSlot == kInvalidSlot) {
							for (std::uint32_t s : Forms::Alias::WitnessB) {
								if (!slotOccupied(s)) { freeSlot = s; break; }
							}
						}

						if (freeSlot != kInvalidSlot) {
							keptAsGuest = true;
							Force(freeSlot, oldOff);
							SetRank(oldOff, f.guestFaction, 0);
							const std::size_t gi = guests_.size();
							guests_.push_back(oldID);
							guestSlots_.push_back(freeSlot);
							guestNames_.emplace_back(oldOff->GetDisplayFullName(), "Guest");
							const bool sideA = IsGuestSideA(gi);
							if (hasPU) {
								constexpr std::int32_t kWeddingGuestPri = 100;
								auto* sitPkg = sideA ? f.guestSitAPkg : f.guestSitBPkg;
								auto* standPkg = sideA ? f.guestStandAPkg : f.guestStandBPkg;
								if (standPkg) Papyrus::CallStatic("ActorUtil", "AddPackageOverride", oldOff, standPkg, kWeddingGuestPri - 1, 0);
								if (sitPkg) Papyrus::CallStatic("ActorUtil", "AddPackageOverride", oldOff, sitPkg, kWeddingGuestPri, 0);
								guestSteered_.insert(oldID);
							}
							if (oldOff->IsInCombat() || oldOff == CurrentDialogueSpeaker()) {
								deferredPlace_.insert(oldID);
							} else {
								auto* venueCell = m[0] ? m[0]->GetParentCell() : nullptr;
								auto* side = sideA ? m[3] : m[4];
								RE::NiPoint3 dest = side->GetPosition();
								bool pickedSpot = false;
								if (venueCell && venueCell->IsAttached()) {
									const auto sitters = ActiveSitters();
									const auto optSeats = Guests::FindReachableFreeSeats(m[3], m[4], kGuestSitRadius, sitters, false);
									std::vector<RE::NiPoint3> usedSpots;
									if (auto* pl = RE::PlayerCharacter::GetSingleton(); pl && pl->GetParentCell() == venueCell) usedSpots.push_back(pl->GetPosition());
									if (nextOff->GetParentCell() == venueCell) usedSpots.push_back(nextOff->GetPosition());
									if (auto* lover = Fiance(); lover && lover->GetParentCell() == venueCell) usedSpots.push_back(lover->GetPosition());
									for (auto id : sitters) {
										if (id == oldID) continue;
										if (auto* s = Ref(id); s && !s->IsDead() && !s->IsDisabled() && s->GetParentCell() == venueCell) {
											if (IsSeatedOnValidSeat(s) &&
												std::min(Dist(s, m[3]), Dist(s, m[4])) < kGuestArrived) {
												usedSpots.push_back(s->GetPosition());
											}
										}
									}
									auto dist2D = [](const RE::NiPoint3& p, const RE::NiPoint3& q) { return std::hypot(p.x - q.x, p.y - q.y); };
									const RE::NiPoint3 origin = side->GetPosition();
									if (optSeats && !optSeats->empty()) {
										std::size_t bestIdx = optSeats->size();
										float bestDist = 1e9f;
										for (std::size_t si = 0; si < optSeats->size(); ++si) {
											const auto& sp = (*optSeats)[si];
											bool taken = false;
											for (const auto& up : usedSpots) {
												if (dist2D(sp.pos, up) < 55.0f) { taken = true; break; }
											}
											if (taken) continue;
											const float d = dist2D(sp.pos, origin);
											if (d < bestDist) { bestDist = d; bestIdx = si; }
										}
										if (bestIdx < optSeats->size()) {
											const auto& sp = (*optSeats)[bestIdx];
											const RE::NiPoint3 fwd{ std::sin(sp.heading), std::cos(sp.heading), 0.0f };
											const RE::NiPoint3 cand = SnapToGround(venueCell, sp.pos, sp.pos + fwd * 40.0f);
											dest = std::abs(cand.z - sp.pos.z) <= kMaxGroundHeightDelta ? cand : sp.pos;
											pickedSpot = true;
										}
									}
									if (!pickedSpot) {
										float bestGmDist = 1e9f;
										for (auto gmID : groundMarkers_) {
											auto* gm = RE::TESForm::LookupByID<RE::TESObjectREFR>(gmID);
											if (!gm) continue;
											const RE::NiPoint3 gp = gm->GetPosition();
											bool taken = false;
											for (const auto& up : usedSpots) {
												if (dist2D(gp, up) < 65.0f) { taken = true; break; }
											}
											if (taken) continue;
											const float d = dist2D(gp, origin);
											if (d < bestGmDist) { bestGmDist = d; dest = gp; pickedSpot = true; }
										}
									}
								}
								if (oldOff->GetParentCell() != venueCell) {
									oldOff->MoveTo(side);
								}
								if (venueCell && venueCell->IsAttached()) {
									oldOff->SetPosition(dest, true);
								}
								oldOff->EvaluatePackage(true, false);
							}
							Native::EvaluateSoon(oldID);
							Later(1500ms, [oldID]() {
								if (auto* a = Ref(oldID); a && a->Is3DLoaded() && !a->IsDead()) {
									a->EvaluatePackage(true, false);
								}
							});
						}
					}

					if (!keptAsGuest) {
						if (waitOutsideFollower && haveVenue && gatheringCloseTriggered_) {
							ApplyFollowerBehavior(m, false);
						} else {
							if (haveVenue && oldAlive && !oldOff->IsInCombat() && oldOff != CurrentDialogueSpeaker() &&
								Dist(oldOff, m[1]) < 250.0f) {
								oldOff->MoveTo(m[3]);
							}
							if (Spouses::Get().IsSpouse(oldID)) {
								Spouses::Get().ApplyHomeFor(oldID);
								strippedHomeSpouses_.erase(oldID);
							}
							Native::EvaluateSoon(oldID);
						}
					}
				}
			} else {
				if (oldID != 0) {
					Native::EvaluateSoon(oldID);
				}
				Native::EvaluateSoon(nextID);
			}
			logger::info("Officiant changed to {} during stage {}", RefLabel(nextOff), static_cast<int>(stage_));
		}

		RefreshStatus();
		Notify(fmt::format("{} will lead the wedding.", nextOff->GetDisplayFullName()));
	}

	void Courtship::SummonMaramal()
	{
		auto* m = Forms::Maramal();
		if (!m || m->IsDead()) {
			Notify("Maramal could not be found.");
			return;
		}
		if (MoveActorNearPlayer(m)) {
			Notify("Summoned Maramal.");
		}
	}

	void Courtship::ForgetVenue(int a_index)
	{
		std::scoped_lock l(lock_);
		const int i = a_index - 1;
		if (i < 0 || i >= static_cast<int>(venues_.size())) return;
		if (stage_ >= Stage::kArranged && venue_ == a_index) {
			Notify("That venue is booked for your wedding.");
			return;
		}
		ClearPreviewOrbs();
		for (auto id : venues_[static_cast<std::size_t>(i)].markers) {
			if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(id)) {
				r->Disable();
				r->SetDelete(true);
			}
		}
		Notify(fmt::format("Venue removed: {}", venues_[static_cast<std::size_t>(i)].name));
		venues_.erase(venues_.begin() + i);
		if (plannedVenue_ >= a_index) plannedVenue_ = std::max(0, plannedVenue_ - 1);
		if (stage_ >= Stage::kArranged && venue_ > a_index) --venue_;
		RefreshStatus();
	}

	void Courtship::Arrange()
	{
		std::scoped_lock l(lock_);
		auto& f = Forms::Get();
		auto* lover = Fiance();
		if (!lover || stage_ != Stage::kEngaged) return;
		if (Divorce::Get().HasOpenDebt()) {
			Notify(fmt::format("Cannot arrange a wedding right now. {}", Divorce::Get().DebtBlockSummary()));
			SyncGlobals();
			return;
		}
		std::array<RE::TESObjectREFR*, 6> m{};
		const int venue = std::clamp(plannedVenue_, 0, static_cast<int>(venues_.size()));
		if (!ResolveVenue(venue, m)) {
			Notify("The chosen venue can't be found. Pick another one in the wedding planner.");
			return;
		}
		auto* officiant = Officiant();
		if (!officiant) {
			Notify("No one to lead the wedding: choose an officiant in the wedding planner.");
			return;
		}
		if (!Running(f.weddingQuest)) {
			StartWeddingQuest();
			Later(1500ms, []() { Courtship::Get().Arrange(); });
			return;
		}
		venue_ = venue;

		// guests: vanilla-style list plus the optional groups, without the officiant
		const auto& cfg = Config();
		std::vector<Guests::Guest> list;
		if (cfg.guests || cfg.guestSpouses || cfg.guestFollowers || cfg.guestFamily || cfg.guestFactions || cfg.guestJarls) {
			list = Guests::Pick(lover);
		}
		std::erase_if(list, [&](const Guests::Guest& g) { return g.ref == officiant->GetFormID() || g.ref == lover->GetFormID(); });
		const std::size_t maxCap = cfg.guestMaxCount > 0
			? std::min<std::size_t>(static_cast<std::size_t>(cfg.guestMaxCount), kMaxGuests)
			: kMaxGuests;
		if (list.size() > maxCap) list.resize(maxCap);

		Force(Forms::Alias::Officiant, officiant);
		Force(Forms::Alias::Lover, lover);
		Force(Forms::Alias::Center, m[0]);
		Force(Forms::Alias::OfficiantMarker, m[1]);
		Force(Forms::Alias::LoverMarker, m[2]);
		Force(Forms::Alias::SideA, m[3]);
		Force(Forms::Alias::SideB, m[4]);
		Force(Forms::Alias::PlayerSpot, m[5]);

		guests_.clear();
		guestSlots_.clear();
		guestNames_.clear();
		followerSteered_.clear();
		followerSlots_.clear();
		std::size_t a = 0, b = 0, extra = 0;
		for (auto& g : list) {
			auto* actor = Ref(g.ref);
			if (!actor) continue;
			std::uint32_t slot;
			if (!g.loverSide && a < 3) slot = Forms::Alias::WitnessA[a++];
			else if (g.loverSide && b < 3) slot = Forms::Alias::WitnessB[b++];
			else if (extra < Forms::Alias::GuestCount) slot = Forms::Alias::GuestFirst + static_cast<std::uint32_t>(extra++);
			else break;
			Force(slot, actor);
			SetRank(actor, f.guestFaction, 0);
			guests_.push_back(g.ref);
			guestSlots_.push_back(slot);
			guestNames_.emplace_back(g.name, g.why);
		}
		if (arrangementGold_ < 0) {
			if (auto* player = RE::PlayerCharacter::GetSingleton(); player && f.gold) {
				arrangementGold_ = ItemCount(player, f.gold);
				logger::info("Locked annulment base gold at wedding arrangement: {} gold", arrangementGold_);
			}
		}
		ceremonyDay_ = std::floor(GameDaysPassed()) + 1.0f;
		stage_ = Stage::kArranged;
		arrangedBlockLogged_ = false;
		debtHoldNotified_ = false;
		QuestStage(Forms::Stage::Arranged);
		Objective(10, true);
		Objective(20, false);
		SyncGlobals();
		ApplySeatLimit();
		const auto all = AllVenues();
		logger::info("Wedding arranged: venue '{}', officiant {}, {} guest(s), day {}", all[static_cast<std::size_t>(venue_)].name,
			RefLabel(officiant), guests_.size(), ceremonyDay_);
		Notify(fmt::format("The wedding with {} will be held at {} from tomorrow. {} guest{} are on their way.", lover->GetDisplayFullName(),
			all[static_cast<std::size_t>(venue_)].name, guests_.size(), guests_.size() == 1 ? "" : "s"));
	}

	void Courtship::ApplySeatLimit()
	{
		if (Config().guestMaxCount > 0 || !Config().guestLimitToSeats || guests_.empty()) return;
		std::array<RE::TESObjectREFR*, 6> m{};
		if (!ResolveVenue(venue_, m)) return;
		const bool ignoreOccupied = stage_ == Stage::kArranged;
		std::optional<std::size_t> seats = Guests::CountReachableFreeSeats(m[3], m[4], kGuestSitRadius, guests_, ignoreOccupied);
		if (!seats && venue_ > 0 && static_cast<std::size_t>(venue_ - 1) < venues_.size()) {
			const auto savedSeats = venues_[static_cast<std::size_t>(venue_ - 1)].realSeatCount;
			if (savedSeats > 0) {
				seats = static_cast<std::size_t>(savedSeats);
				logger::info("Seat limit: venue not loaded yet, using saved chair count ({})", *seats);
			}
		}
		if (!seats) {
			logger::info("Seat limit: venue not loaded yet, checked again on the wedding day");
			return;
		}
		if (*seats == 0) {
			logger::info("Seat limit: venue has 0 reachable free chairs, keeping all {} guest(s) for ground seating", guests_.size());
			return;
		}
		std::size_t cap = *seats;
		if (venue_ == 0) {
			// CountReachableFreeSeats() excludes Dinya's and Briehl's reserved seats, so don't count them against regular seats.
			for (auto id : guests_) {
				if (id == Forms::Vanilla::DinyaRef || id == Forms::Vanilla::BriehlRef) ++cap;
			}
		}
		if (guests_.size() <= cap) return;
		auto& f = Forms::Get();
		std::size_t dropped = 0;
		const bool keepArrived = stage_ >= Stage::kGathering;
		for (std::size_t i = guests_.size(); i > 0 && guests_.size() > cap; --i) {
			const std::size_t idx = i - 1;
			const auto id = guests_[idx];
			auto* actor = Ref(id);
			// On the wedding day, never un-invite guests who already walked to the venue:
			// dropping them inside the room leaves them sandboxing right in front of the ceremony.
			if (keepArrived && actor && Dist(actor, m[0]) < kStartDistance) continue;
			if (idx < guestSlots_.size() && guestSlots_[idx] != kInvalidSlot) {
				ClearAlias(guestSlots_[idx]);
			} else if (f.weddingQuest) {
				for (auto* base : f.weddingQuest->aliases) {
					if (!base || base->GetVMTypeID() != RE::BGSRefAlias::VMTYPEID) continue;
					auto* refAlias = static_cast<RE::BGSRefAlias*>(base);
					if (auto* ref = refAlias->GetReference(); ref && ref->GetFormID() == id) {
						Papyrus::CallAliasMethod(refAlias, "ReferenceAlias", "Clear");
					}
				}
			}
			if (actor) SetRank(actor, f.guestFaction, -1);
			Native::EvaluateSoon(id);
			guests_.erase(guests_.begin() + static_cast<std::ptrdiff_t>(idx));
			if (idx < guestSlots_.size()) guestSlots_.erase(guestSlots_.begin() + static_cast<std::ptrdiff_t>(idx));
			if (idx < guestNames_.size()) guestNames_.erase(guestNames_.begin() + static_cast<std::ptrdiff_t>(idx));
			++dropped;
		}
		if (dropped > 0) {
			logger::info("Seat limit: {} seat(s) (cap {}), {} guest(s) sent home ({} kept)", *seats, cap, dropped, guests_.size());
		}
	}

	namespace
	{
		enum class MarkerDeleteResult { kDeleted, kNotFound, kWrongBase };

		MarkerDeleteResult TryDeleteGroundMarker(RE::FormID a_id)
		{
			auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(a_id);
			if (!r) return MarkerDeleteResult::kNotFound;
			auto* base = r->GetBaseObject();
			if (!base || base->GetFormID() != Forms::Vanilla::SitCrossLeggedMarker) {
				logger::warn("Ground-sit marker {:08X} refers to unexpected base {:08X}; dropping ID without deleting",
					a_id, base ? base->GetFormID() : 0);
				return MarkerDeleteResult::kWrongBase;
			}
			r->Disable();
			r->SetDelete(true);
			return MarkerDeleteResult::kDeleted;
		}
	}

	void Courtship::DeleteGroundMarkersNow(const std::vector<RE::FormID>& a_ids)
	{
		std::scoped_lock l(lock_);
		for (auto id : a_ids) {
			// Remove from deferredMarkers_ if it was waiting for a deferred delete timer.
			std::erase(deferredMarkers_, id);
			const auto res = TryDeleteGroundMarker(id);
			if (res == MarkerDeleteResult::kNotFound &&
				std::ranges::find(pendingCleanupMarkers_, id) == pendingCleanupMarkers_.end()) {
				pendingCleanupMarkers_.push_back(id);
				logger::warn("Ground-sit marker {:08X} not found during cleanup; will retry later", id);
			}
		}
	}

	void Courtship::RetryPendingGroundCleanup()
	{
		if (pendingCleanupMarkers_.empty()) return;
		std::vector<RE::FormID> remaining;
		std::size_t deleted = 0;
		std::size_t dropped = 0;
		for (auto id : pendingCleanupMarkers_) {
			const auto res = TryDeleteGroundMarker(id);
			if (res == MarkerDeleteResult::kDeleted) {
				++deleted;
			} else if (res == MarkerDeleteResult::kWrongBase) {
				++dropped;
			} else {
				remaining.push_back(id);
			}
		}
		pendingCleanupMarkers_ = std::move(remaining);
		if (deleted > 0 || dropped > 0) {
			logger::info("Cleaned up {} deferred ground-sit marker(s), dropped {} invalid ID(s) ({} still pending)",
				deleted, dropped, pendingCleanupMarkers_.size());
		}
	}

	void Courtship::CleanupGroundMarkers(bool a_defer, std::vector<RE::FormID> a_reevalAfter)
	{
		std::scoped_lock l(lock_);
		groundMarkersPlaced_ = false;
		groundMarkersTargetSitters_ = 0;
		if (groundMarkers_.empty()) {
			for (auto id : a_reevalAfter) Native::EvaluateSoon(id);
			return;
		}
		auto toDelete = std::move(groundMarkers_);
		groundMarkers_.clear();
		if (a_defer) {
			// Keep IDs in deferredMarkers_ so a save made during the 3.5 s window still tracks them.
			for (auto id : toDelete) {
				if (std::ranges::find(deferredMarkers_, id) == deferredMarkers_.end()) {
					deferredMarkers_.push_back(id);
				}
			}
			for (auto id : a_reevalAfter) Native::EvaluateSoon(id);
			// Give seated guests a moment to stand up after their sit packages end before deleting the markers.
			Later(3500ms, [toDelete = std::move(toDelete)]() {
				Courtship::Get().DeleteGroundMarkersNow(toDelete);
			});
		} else {
			DeleteGroundMarkersNow(toDelete);
			for (auto id : a_reevalAfter) Native::EvaluateSoon(id);
		}
	}

	void Courtship::PlaceGroundSitMarkers(const std::array<RE::TESObjectREFR*, 6>& a_m, std::size_t a_count, const std::vector<RE::NiPoint3>* a_avoid)
	{
		if (a_count == 0) return;
		auto* marker = Forms::Get().sitCrossLegged;
		auto* cell = a_m[0] ? a_m[0]->GetParentCell() : nullptr;
		if (!marker || !cell || !cell->IsAttached()) return;

		const RE::NiPoint3 center = a_m[0]->GetPosition();
		const RE::NiPoint3 sideA = a_m[3]->GetPosition();
		const RE::NiPoint3 sideB = a_m[4]->GetPosition();
		const RE::NiPoint3 mid = (sideA + sideB) * 0.5f;
		RE::NiPoint3 back{ mid.x - center.x, mid.y - center.y, 0.0f };
		const float backLen = std::hypot(back.x, back.y);
		if (backLen > 10.0f) {
			back.x /= backLen;
			back.y /= backLen;
		} else {
			const float a = a_m[0]->GetAngleZ();
			back = { -std::sin(a), -std::cos(a), 0.0f };
		}
		const RE::NiPoint3 right{ back.y, -back.x, 0.0f };

		std::vector<RE::NiPoint3> seats;
		for (auto& s : Guests::FindSeatsNear(a_m[0], kSeatRadius)) seats.push_back(s.pos);
		const RE::NiPoint3 keepClear[4] = {
			center,
			a_m[1]->GetPosition(),
			a_m[2]->GetPosition(),
			a_m[5]->GetPosition()
		};
		std::vector<RE::NiPoint3> placed;
		for (auto id : groundMarkers_) {
			if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(id)) placed.push_back(r->GetPosition());
		}

		auto dist2D = [](const RE::NiPoint3& p, const RE::NiPoint3& q) {
			return std::hypot(p.x - q.x, p.y - q.y);
		};

		auto trySpot = [&](const RE::NiPoint3& origin, const RE::NiPoint3& desired) -> bool {
			const RE::NiPoint3 pos = SnapToGround(cell, origin, desired);
			if (std::abs(pos.z - origin.z) > kMaxGroundHeightDelta) return false;
			if (dist2D(pos, origin) > 620.0f) return false;
			for (auto& kc : keepClear) {
				if (dist2D(pos, kc) < 130.0f) return false;
			}
			for (auto& sp : seats) {
				if (dist2D(pos, sp) < 80.0f) return false;
			}
			for (auto& pp : placed) {
				if (dist2D(pos, pp) < 85.0f) return false;
			}
			if (a_avoid) {
				for (const auto& ap : *a_avoid) {
					if (dist2D(pos, ap) < 66.0f) return false;
				}
			}
			auto ref = a_m[0]->PlaceObjectAtMe(marker, true);
			if (!ref) return false;
			const float facing = std::atan2(center.x - pos.x, center.y - pos.y);
			ref->data.angle = RE::NiPoint3{ 0.0f, 0.0f, facing };
			ref->SetPosition(pos);
			groundMarkers_.push_back(ref->GetFormID());
			placed.push_back(pos);
			return true;
		};

		// Use pre-arranged floor seats from MarkVenue first (if this is a custom venue with a saved layout).
		if (venue_ > 0 && static_cast<std::size_t>(venue_ - 1) < venues_.size()) {
			const auto& planned = venues_[static_cast<std::size_t>(venue_ - 1)].floorSeats;
			for (const auto& spot : planned) {
				if (groundMarkers_.size() >= a_count) break;
				bool blocked = false;
				for (const auto& pp : placed) {
					if (dist2D(spot.pos, pp) < 70.0f) { blocked = true; break; }
				}
				if (!blocked && a_avoid) {
					for (const auto& ap : *a_avoid) {
						if (dist2D(spot.pos, ap) < 66.0f) { blocked = true; break; }
					}
				}
				if (blocked) continue;
				auto ref = a_m[0]->PlaceObjectAtMe(marker, true);
				if (!ref) continue;
				ref->data.angle = RE::NiPoint3{ 0.0f, 0.0f, spot.heading };
				ref->SetPosition(spot.pos);
				groundMarkers_.push_back(ref->GetFormID());
				placed.push_back(spot.pos);
			}
		}

		// Staggered rows expanding outward and backward from SideA and SideB (alternating sides),
		// staying clear of existing chairs/benches so physical seats are used first.
		constexpr float kStep = 95.0f;
		constexpr float kRowOffsets[] = { 0.0f, 1.0f, -1.0f, 2.0f, -2.0f, 3.0f, -3.0f };
		constexpr float kColOffsets[] = { 0.0f, 1.0f, -1.0f, 2.0f, -2.0f, 3.0f, -3.0f };
		for (float rOff : kRowOffsets) {
			for (float cOff : kColOffsets) {
				if (groundMarkers_.size() >= a_count) break;
				const float stagger = (static_cast<int>(rOff) & 1) ? 0.5f * kStep : 0.0f;
				const RE::NiPoint3 delta = back * (rOff * kStep) + right * (cOff * kStep + stagger);
				trySpot(sideA, sideA + delta);
				if (groundMarkers_.size() >= a_count) break;
				trySpot(sideB, sideB + back * (rOff * kStep) - right * (cOff * kStep + stagger));
			}
			if (groundMarkers_.size() >= a_count) break;
		}
		groundMarkersPlaced_ = !groundMarkers_.empty();
		logger::info("Placed {} ground-sit marker(s) for overflow wedding guests (requested {})", groundMarkers_.size(), a_count);
	}

	void Courtship::DisablePrayerMarkersNear(const std::array<RE::TESObjectREFR*, 6>& a_m)
	{
		if (!disabledPrayerMarkers_.empty()) {
			RestorePrayerMarkers();
		}
		auto* cell = a_m[0] ? a_m[0]->GetParentCell() : nullptr;
		if (!cell || !cell->IsAttached() || !a_m[3] || !a_m[4]) return;
		const auto posA = a_m[3]->GetPosition();
		const auto posB = a_m[4]->GetPosition();
		constexpr float kPrayerDisableRadius = kGuestSitRadius + 150.0f;
		std::size_t disabledCount = 0;
		cell->ForEachReference([&](RE::TESObjectREFR* r) {
			if (!r || r->IsDisabled() || r->IsDeleted()) return RE::BSContainer::ForEachResult::kContinue;
			auto* base = r->GetBaseObject();
			if (!base || base->GetFormType() != RE::FormType::Furniture) return RE::BSContainer::ForEachResult::kContinue;
			if (!Forms::IsPrayerMarker(base->GetFormID())) return RE::BSContainer::ForEachResult::kContinue;
			const auto p = r->GetPosition();
			if (std::min(p.GetDistance(posA), p.GetDistance(posB)) > kPrayerDisableRadius) return RE::BSContainer::ForEachResult::kContinue;
			r->Disable();
			const auto id = r->GetFormID();
			if (std::ranges::find(disabledPrayerMarkers_, id) == disabledPrayerMarkers_.end()) {
				disabledPrayerMarkers_.push_back(id);
			}
			++disabledCount;
			return RE::BSContainer::ForEachResult::kContinue;
		});
		if (disabledCount > 0) {
			logger::info("Temporarily disabled {} prayer marker(s) near wedding guest sides", disabledCount);
		}
	}

	void Courtship::RestorePrayerMarkers()
	{
		if (disabledPrayerMarkers_.empty()) return;
		std::size_t restored = 0;
		std::size_t deferred = 0;
		for (auto id : disabledPrayerMarkers_) {
			auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
			if (!r) {
				if (std::ranges::find(pendingRestorePrayerMarkers_, id) == pendingRestorePrayerMarkers_.end()) {
					pendingRestorePrayerMarkers_.push_back(id);
				}
				++deferred;
				continue;
			}
			auto* base = r->GetBaseObject();
			if (r->IsDeleted() || !base || !Forms::IsPrayerMarker(base->GetFormID())) continue;
			if (r->IsDisabled()) {
				r->Enable(false);
				++restored;
			}
		}
		disabledPrayerMarkers_.clear();
		if (restored > 0 || deferred > 0) {
			logger::info("Restored {} prayer marker(s) ({} deferred for retry)", restored, deferred);
		}
	}

	void Courtship::RetryPendingPrayerRestore()
	{
		if (pendingRestorePrayerMarkers_.empty()) return;
		std::vector<RE::FormID> remaining;
		std::size_t restored = 0;
		for (auto id : pendingRestorePrayerMarkers_) {
			auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
			if (!r) {
				remaining.push_back(id);
				continue;
			}
			auto* base = r->GetBaseObject();
			if (r->IsDeleted() || !base || !Forms::IsPrayerMarker(base->GetFormID())) continue;
			if (r->IsDisabled()) {
				r->Enable(false);
				++restored;
			}
		}
		pendingRestorePrayerMarkers_ = std::move(remaining);
		if (restored > 0) {
			logger::info("Restored {} deferred prayer marker(s) ({} still pending)", restored, pendingRestorePrayerMarkers_.size());
		}
	}

	std::vector<RE::FormID> Courtship::ActiveSitters() const
	{
		std::vector<RE::FormID> out = guests_;
		if (Config().weddingFollowerBehavior != 1) return out;
		for (std::size_t i = 0; i < followerSteered_.size(); ++i) {
			const auto id = followerSteered_[i];
			const bool hasOwnSlot = (i < followerSlots_.size()) && (followerSlots_[i] != 0);
			if (hasOwnSlot || std::ranges::find(out, id) == out.end()) {
				if (std::ranges::find(out, id) == out.end()) out.push_back(id);
			}
		}
		return out;
	}

	void Courtship::SpreadJammedGuests(const std::array<RE::TESObjectREFR*, 6>& a_m)
	{
		auto* cell = a_m[0] ? a_m[0]->GetParentCell() : nullptr;
		if (!cell || !cell->IsAttached()) return;
		const auto sitters = ActiveSitters();
		std::vector<RE::Actor*> arrived;
		std::vector<RE::Actor*> stuckStanding;
		for (auto id : sitters) {
			auto* g = Ref(id);
			if (!g || !g->Is3DLoaded() || g->IsDead()) continue;
			if (std::min(Dist(g, a_m[3]), Dist(g, a_m[4])) >= kGuestArrived) continue;
			arrived.push_back(g);
			if (IsSeatedOnValidSeat(g)) {
				guestLastPos_.erase(id);
				guestStuckTicks_.erase(id);
				continue;
			}
			const auto curPos = g->GetPosition();
			auto it = guestLastPos_.find(id);
			if (it != guestLastPos_.end() && curPos.GetDistance(it->second) < 15.0f) {
				++guestStuckTicks_[id];
				stuckStanding.push_back(g);
			} else {
				guestStuckTicks_[id] = 0;
			}
			guestLastPos_[id] = curPos;
		}
		for (std::size_t i = 0; i < stuckStanding.size(); ++i) {
			auto* g = stuckStanding[i];
			const auto pg = g->GetPosition();
			RE::Actor* blocker = nullptr;
			float bestDist = 65.0f;
			for (auto* other : arrived) {
				if (other == g) continue;
				const float d = std::hypot(pg.x - other->GetPosition().x, pg.y - other->GetPosition().y);
				if (d < bestDist) {
					bestDist = d;
					blocker = other;
				}
			}
			if (!blocker) continue;
			const auto pb = blocker->GetPosition();
			const float dx = pg.x - pb.x;
			const float dy = pg.y - pb.y;
			const float angle = bestDist > 1.0f ? std::atan2(dy, dx) : (static_cast<float>(i) * 1.1f);
			const RE::NiPoint3 nudged{ pg.x + std::cos(angle) * 75.0f, pg.y + std::sin(angle) * 75.0f, pg.z };
			const RE::NiPoint3 snapped = SnapToGround(cell, pg, nudged);
			if (std::abs(snapped.z - pg.z) > kMaxGroundHeightDelta) continue;
			g->SetPosition(snapped, true);
			guestLastPos_[g->GetFormID()] = snapped;
			g->EvaluatePackage(true, false);
		}
	}

	void Courtship::HelpUnseatedSitters(const std::array<RE::TESObjectREFR*, 6>& a_m)
	{
		const auto sitters = ActiveSitters();
		const std::size_t totalSitters = sitters.size();
		if (totalSitters == 0) return;

		RE::Actor* dialogueSpeaker = nullptr;
		if (auto* ui = RE::UI::GetSingleton(); ui && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) {
			if (auto* mtm = RE::MenuTopicManager::GetSingleton()) {
				if (auto sp = mtm->speaker.get()) dialogueSpeaker = sp->As<RE::Actor>();
			}
		}

		std::vector<RE::NiPoint3> groundPos;
		groundPos.reserve(groundMarkers_.size());
		for (auto mid : groundMarkers_) {
			if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(mid); r && !r->IsDeleted() && !r->IsDisabled()) {
				groundPos.push_back(r->GetPosition());
			}
		}

		std::size_t seatedOnChairs = 0;
		for (auto id : sitters) {
			auto* g = Ref(id);
			if (!g || !g->Is3DLoaded() || g->IsDead()) continue;
			if (IsSeatedOnValidSeat(g)) {
				const auto pos = g->GetPosition();
				const bool onFloor = std::ranges::any_of(groundPos, [&](const RE::NiPoint3& gp) {
					return pos.GetDistance(gp) < 45.0f;
				});
				if (!onFloor) ++seatedOnChairs;
				helpSitterState_.erase(id);
			}
		}
		const bool noFreeChair = venueRealSeats_ == 0 || seatedOnChairs >= venueRealSeats_;

		constexpr float kUnseatedTimeoutSeconds = 10.0f;
		constexpr float kRetryIntervalSeconds = 10.0f;
		std::vector<RE::Actor*> toHelp;
		std::vector<RE::Actor*> toStand;
		for (auto id : sitters) {
			auto* g = Ref(id);
			if (!g || !g->Is3DLoaded() || g->IsDead() || g->IsInCombat()) continue;
			if (g == dialogueSpeaker) continue;
			if (std::min(Dist(g, a_m[3]), Dist(g, a_m[4])) >= kGuestArrived) continue;
			if (IsSeatedOnValidSeat(g)) continue;

			auto& hs = helpSitterState_[id];
			if (hs.sitRemoved) continue;
			const auto curPos = g->GetPosition();
			const bool stationary = hs.hasPos && curPos.GetDistance(hs.lastPos) < 15.0f;
			hs.lastPos = curPos;
			hs.hasPos = true;
			if (hs.unseatedSince < 0.0f) hs.unseatedSince = sitterClock_;

			if (hs.attempts == 0) {
				if (noFreeChair || stationary || (sitterClock_ - hs.unseatedSince >= kUnseatedTimeoutSeconds)) {
					toHelp.push_back(g);
				}
			} else if (hs.attempts == 1) {
				if (sitterClock_ - hs.lastHelpAt >= kRetryIntervalSeconds) {
					toHelp.push_back(g);
				}
			} else {
				if (sitterClock_ - hs.lastHelpAt >= kRetryIntervalSeconds) {
					toStand.push_back(g);
				}
			}
		}

		if (!toHelp.empty()) {
			const std::size_t before = groundMarkers_.size();
			const auto targetCount = std::min(totalSitters, before + toHelp.size());
			if (targetCount > before) {
				PlaceGroundSitMarkers(a_m, targetCount);
			}
			for (auto* g : toHelp) {
				const auto id = g->GetFormID();
				auto& hs = helpSitterState_[id];
				++hs.attempts;
				hs.lastHelpAt = sitterClock_;
				g->EvaluatePackage(true, false);
				Native::EvaluateSoon(id);
			}
		}

		if (!toStand.empty()) {
			auto& f = Forms::Get();
			const bool hasPU = Papyrus::HasPapyrusUtil();
			for (auto* g : toStand) {
				const auto id = g->GetFormID();
				helpSitterState_[id].sitRemoved = true;
				if (hasPU) {
					if (f.guestSitAPkg) Papyrus::CallStatic("ActorUtil", "RemovePackageOverride", g, f.guestSitAPkg);
					if (f.guestSitBPkg) Papyrus::CallStatic("ActorUtil", "RemovePackageOverride", g, f.guestSitBPkg);
				}
				g->EvaluatePackage(true, false);
				Native::EvaluateSoon(id);
				logger::info("Unseated sitter {} still standing after 2 tries: removed sit package so calm standing takes over", RefLabel(g));
			}
		}
	}

	void Courtship::LogUnseatedSitters(const std::array<RE::TESObjectREFR*, 6>& a_m, const char* a_phase) const
	{
		const auto sitters = ActiveSitters();
		std::string seatedFurn;
		for (auto id : sitters) {
			auto* g = Ref(id);
			if (!g || g->IsDead() || g->IsDisabled()) continue;
			const RE::FormID furnBase = OccupiedFurnitureBaseID(g);
			if (IsSeatedOnValidSeat(g)) {
				if (!seatedFurn.empty()) seatedFurn += ", ";
				seatedFurn += fmt::format("{}={:08X}", g->GetDisplayFullName(), furnBase);
				continue;
			}
			const float dist = std::min(Dist(g, a_m[3]), Dist(g, a_m[4]));
			auto* pkg = g->GetCurrentPackage();
			const RE::FormID pkgID = pkg ? pkg->GetFormID() : 0;
			const auto* pkgFile = pkg ? pkg->GetFile(0) : nullptr;
			const std::string_view pkgPlugin = pkgFile ? pkgFile->GetFilename() : "none"sv;
			const bool isFollower = std::ranges::find(followerSteered_, id) != followerSteered_.end();
			logger::info("Wedding [{}] unseated {}: {} dist={:.0f} pkg={:08X} ({}) furn={:08X} seats={} floor={}",
				a_phase, isFollower ? "follower" : "guest", RefLabel(g), dist, pkgID, pkgPlugin, furnBase,
				venueRealSeats_, groundMarkers_.size());
		}
		if (!seatedFurn.empty()) {
			logger::info("Wedding [{}] seated furniture: {}", a_phase, seatedFurn);
		}
	}

	// ------------------------------------------------------------------ wedding day

	void Courtship::PlaceDeferredParty(const std::array<RE::TESObjectREFR*, 6>& a_m)
	{
		if (deferredPlace_.empty()) return;
		auto* venueCell = a_m[0] ? a_m[0]->GetParentCell() : nullptr;
		if (!venueCell || !venueCell->IsAttached()) return;
		auto* dialogueSpeaker = CurrentDialogueSpeaker();

		std::vector<RE::FormID> placedNow;
		if (auto* off = Officiant(); off && deferredPlace_.contains(off->GetFormID())) {
			if (off->IsDead()) {
				placedNow.push_back(off->GetFormID());
			} else if (!off->IsInCombat() && off != dialogueSpeaker) {
				if (Dist(off, a_m[1]) >= kInPlace) off->MoveTo(a_m[1]);
				off->EvaluatePackage(true, false);
				placedNow.push_back(off->GetFormID());
			}
		}
		if (auto* lover = Fiance(); lover && deferredPlace_.contains(lover->GetFormID())) {
			if (lover->IsDead()) {
				placedNow.push_back(lover->GetFormID());
			} else if (!lover->IsInCombat() && lover != dialogueSpeaker) {
				if (Dist(lover, a_m[2]) >= kInPlace) lover->MoveTo(a_m[2]);
				lover->EvaluatePackage(true, false);
				placedNow.push_back(lover->GetFormID());
			}
		}

		// Collect any deferred guests ready to be placed.
		std::vector<std::size_t> readyGuestIdx;
		for (std::size_t gi = 0; gi < guests_.size(); ++gi) {
			const auto id = guests_[gi];
			if (!deferredPlace_.contains(id)) continue;
			auto* g = Ref(id);
			if (!g || g->IsDead() || g->IsDisabled()) {
				placedNow.push_back(id);
				continue;
			}
			if (g->IsInCombat() || g == dialogueSpeaker) continue;
			readyGuestIdx.push_back(gi);
		}

		if (!readyGuestIdx.empty()) {
			const auto sitters = ActiveSitters();
			const auto optSeats = Guests::FindReachableFreeSeats(a_m[3], a_m[4], kGuestSitRadius, sitters, false);
			const auto& seatSpots = optSeats ? *optSeats : std::vector<Guests::SeatSpot>{};
			std::vector<RE::NiPoint3> usedSpots;
			if (auto* pl = RE::PlayerCharacter::GetSingleton(); pl && pl->GetParentCell() == venueCell) usedSpots.push_back(pl->GetPosition());
			if (auto* off = Officiant(); off && off->GetParentCell() == venueCell) usedSpots.push_back(off->GetPosition());
			if (auto* lover = Fiance(); lover && lover->GetParentCell() == venueCell) usedSpots.push_back(lover->GetPosition());
			for (auto id : sitters) {
				if (auto* s = Ref(id); s && !s->IsDead() && !s->IsDisabled() && s->GetParentCell() == venueCell) {
					usedSpots.push_back(s->GetPosition());
				}
			}
			auto dist2D = [](const RE::NiPoint3& p, const RE::NiPoint3& q) { return std::hypot(p.x - q.x, p.y - q.y); };
			std::vector<bool> claimedSeats(seatSpots.size(), false);
			for (std::size_t gi : readyGuestIdx) {
				auto* g = Ref(guests_[gi]);
				if (!g) continue;
				const bool alreadySeatedHere = IsSeatedOnValidSeat(g) &&
					std::min(Dist(g, a_m[3]), Dist(g, a_m[4])) < kGuestArrived;
				if (!alreadySeatedHere) {
					auto* side = IsGuestSideA(gi) ? a_m[3] : a_m[4];
					const RE::NiPoint3 origin = side->GetPosition();
					RE::NiPoint3 dest = origin;
					bool pickedSpot = false;
					std::size_t bestIdx = seatSpots.size();
					float bestDist = 1e9f;
					for (std::size_t si = 0; si < seatSpots.size(); ++si) {
						if (claimedSeats[si]) continue;
						const auto& sp = seatSpots[si];
						bool taken = false;
						for (const auto& up : usedSpots) {
							if (dist2D(sp.pos, up) < 55.0f) { taken = true; break; }
						}
						if (taken) continue;
						const float d = dist2D(sp.pos, origin);
						if (d < bestDist) { bestDist = d; bestIdx = si; }
					}
					if (bestIdx < seatSpots.size()) {
						claimedSeats[bestIdx] = true;
						const auto& sp = seatSpots[bestIdx];
						const RE::NiPoint3 fwd{ std::sin(sp.heading), std::cos(sp.heading), 0.0f };
						const RE::NiPoint3 cand = SnapToGround(venueCell, sp.pos, sp.pos + fwd * 40.0f);
						dest = std::abs(cand.z - sp.pos.z) <= kMaxGroundHeightDelta ? cand : sp.pos;
						pickedSpot = true;
					} else {
						float bestGmDist = 1e9f;
						for (auto gmID : groundMarkers_) {
							auto* gm = RE::TESForm::LookupByID<RE::TESObjectREFR>(gmID);
							if (!gm) continue;
							const RE::NiPoint3 gp = gm->GetPosition();
							bool taken = false;
							for (const auto& up : usedSpots) {
								if (dist2D(gp, up) < 65.0f) { taken = true; break; }
							}
							if (taken) continue;
							const float d = dist2D(gp, origin);
							if (d < bestGmDist) { bestGmDist = d; dest = gp; pickedSpot = true; }
						}
					}
					if (g->GetParentCell() != venueCell) g->MoveTo(side);
					if (pickedSpot) {
						g->SetPosition(dest, true);
						usedSpots.push_back(dest);
					}
				}
				g->EvaluatePackage(true, false);
				Native::EvaluateSoon(g->GetFormID());
				placedNow.push_back(g->GetFormID());
			}
		}
		for (auto id : placedNow) deferredPlace_.erase(id);
		if (!placedNow.empty()) {
			logger::info("Placed {} deferred wedding participant(s) ({} still waiting on combat/dialogue)",
				placedNow.size(), deferredPlace_.size());
		}
	}

	void Courtship::BeginGathering()
	{
		if (Divorce::Get().HasOpenDebt()) {
			if (!debtHoldNotified_) {
				debtHoldNotified_ = true;
				Notify(fmt::format("Your wedding is on hold. {}", Divorce::Get().DebtBlockSummary()));
			}
			return;
		}
		ClearPreviewOrbs();
		stage_ = Stage::kGathering;
		waited_ = 0.0f;
		altarWait_ = 0.0f;
		arrived_ = 0;
		readyNotified_ = false;
		settleNotified_ = false;
		gatheringCloseTriggered_ = false;
		missingPrincipalNotified_ = false;
		arrangedBlockLogged_ = false;
		debtHoldNotified_ = false;
		deferredPlace_.clear();
		strippedHomeSpouses_.clear();
		officiantLastPos_ = {};
		officiantStuckTicks_ = 0;
		guestLastPos_.clear();
		guestStuckTicks_.clear();
		helpSitterState_.clear();
		sitterClock_ = 0.0f;
		ceremonySpouse_ = 0;
		groundMarkersTargetSitters_ = 0;
		groundMarkersPlaced_ = false;
		std::array<RE::TESObjectREFR*, 6> m{};
		const bool haveVenue = ResolveVenue(venue_, m);
		bool cleanupOldVenueMarkers = false;
		if (!groundMarkers_.empty()) {
			bool sameVenue = haveVenue && m[0] != nullptr;
			if (sameVenue) {
				std::size_t validAtVenue = 0;
				for (auto id : groundMarkers_) {
					auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
					if (!r || r->IsDeleted() || Dist(r, m[0]) >= 1500.0f) {
						sameVenue = false;
						break;
					}
					++validAtVenue;
				}
				if (validAtVenue == 0) sameVenue = false;
			}
			if (sameVenue) {
				groundMarkersPlaced_ = true;
				logger::info("Reusing {} existing ground-sit marker(s) from previous gathering", groundMarkers_.size());
			} else {
				cleanupOldVenueMarkers = true;
			}
		}
		SetGlobal(Forms::Get().wedPhase, 1.0f);
		if (auto* q = Forms::Get().weddingQuest; !q || q->GetCurrentStageID() < Forms::Stage::Day) {
			QuestStage(Forms::Stage::Day);
		}
		if (haveVenue) {
			auto ensureAlias = [](std::uint32_t a_slot, RE::TESObjectREFR* a_expected) {
				if (!a_expected) return;
				auto* al = AliasByID(Forms::Get().weddingQuest, a_slot);
				if (!al || al->GetReference() != a_expected) {
					Force(a_slot, a_expected);
				}
			};
			ensureAlias(Forms::Alias::Officiant, Officiant());
			ensureAlias(Forms::Alias::Lover, Fiance());
			ensureAlias(Forms::Alias::Center, m[0]);
			ensureAlias(Forms::Alias::OfficiantMarker, m[1]);
			ensureAlias(Forms::Alias::LoverMarker, m[2]);
			ensureAlias(Forms::Alias::SideA, m[3]);
			ensureAlias(Forms::Alias::SideB, m[4]);
			ensureAlias(Forms::Alias::PlayerSpot, m[5]);
			// If the officiant is an existing spouse, temporarily strip their home sandbox override so it doesn't fight the ceremony.
			if (auto* off = Officiant(); off && Spouses::Get().IsSpouse(off->GetFormID()) && Papyrus::HasPapyrusUtil()) {
				for (auto* pkg : Forms::AllHomePackages()) {
					Papyrus::CallStatic("ActorUtil", "RemovePackageOverride", off, pkg);
				}
				strippedHomeSpouses_.insert(off->GetFormID());
				Native::EvaluateSoon(off->GetFormID());
			}
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* venueCell = (haveVenue && m[0]) ? m[0]->GetParentCell() : nullptr;
		const bool isInteriorVenue = venueCell && venueCell->IsInteriorCell();
		const bool playerClose = !haveVenue || isInteriorVenue || (player && Dist(player, m[0]) < kStartDistance);
		gatheringCloseTriggered_ = playerClose;

		// Apply seat limit BEFORE placing guests so excess guests are dropped cleanly while still away.
		ReleaseFollowerBehavior();
		ApplySeatLimit();
		ApplyGuestPackages(!playerClose, true);
		venueRealSeats_ = 0;
		if (haveVenue && playerClose) {
			ApplyFollowerBehavior(m, true);
		}
		if (cleanupOldVenueMarkers) {
			// Venue changed since the previous gathering: ask any seated guests to stand up,
			// wait a few seconds, then delete the old markers.
			auto sittersToReeval = ActiveSitters();
			for (auto id : sittersToReeval) {
				if (auto* g = Ref(id); g && g->Is3DLoaded()) {
					auto* st = g->AsActorState();
					if (st && st->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) {
						g->EvaluatePackage(true, false);
					}
				}
			}
			logger::info("Venue changed since previous gathering: deferring cleanup of {} old ground-sit marker(s)", groundMarkers_.size());
			CleanupGroundMarkers(true, std::move(sittersToReeval));
		}
		if (haveVenue) {
			std::unordered_set<RE::FormID> evictedFromPrayer;
			for (auto id : guests_) {
				auto* g = Ref(id);
				if (!g || g->IsDead() || g->IsDisabled()) continue;
				if (auto* furn = OccupiedFurniture(g)) {
					auto* base = furn->GetBaseObject();
					const RE::FormID furnBase = base ? base->GetFormID() : 0;
					if (furnBase && Forms::IsPrayerMarker(furnBase)) {
						evictedFromPrayer.insert(id);
						logger::info("BeginGathering: guest {} is using prayer marker {:08X} (base {:08X}); evicting immediately",
							RefLabel(g), furn->GetFormID(), furnBase);
					}
				}
			}
			DisablePrayerMarkersNear(m);
			const auto sitters = ActiveSitters();
			const auto optSeats = Guests::FindReachableFreeSeats(m[3], m[4], kGuestSitRadius, sitters, false);
			const auto seatSpots = optSeats ? *optSeats : std::vector<Guests::SeatSpot>{};
			if (optSeats) {
				venueRealSeats_ = seatSpots.size();
				if (venue_ == 0) {
					for (auto id : guests_) {
						if (id == Forms::Vanilla::DinyaRef || id == Forms::Vanilla::BriehlRef) ++venueRealSeats_;
					}
				}
			}
			const std::size_t totalSitters = sitters.size();
			// Spawn pre-arranged (or dynamically planned) floor markers immediately if sitters exceed real chairs,
			// so guests can sit right away. Markers are deleted after the wedding ends.
			if (totalSitters > 0) {
				const std::size_t floorNeeded = venueRealSeats_ == 0
					? totalSitters + 2
					: (totalSitters > venueRealSeats_ ? (totalSitters - venueRealSeats_ + 2) : 0);
				if (floorNeeded > 0 && groundMarkers_.size() < floorNeeded) {
					groundMarkersTargetSitters_ = totalSitters;
					PlaceGroundSitMarkers(m, floorNeeded);
				}
			}
			auto* dialogueSpeaker = CurrentDialogueSpeaker();
			// Place officiant and fiance (skipping anyone in combat or currently in dialogue with the player).
			if (auto* off = Officiant(); off && !off->IsDead()) {
				if (off->IsInCombat() || off == dialogueSpeaker) {
					deferredPlace_.insert(off->GetFormID());
				} else if (Dist(off, m[1]) >= kInPlace) {
					off->MoveTo(m[1]);
					off->EvaluatePackage(true, false);
				}
			}
			if (auto* lover = Fiance(); lover && !lover->IsDead()) {
				if (lover->IsInCombat() || lover == dialogueSpeaker) {
					deferredPlace_.insert(lover->GetFormID());
				} else if (Dist(lover, m[2]) >= kInPlace) {
					lover->MoveTo(m[2]);
					lover->EvaluatePackage(true, false);
				}
			}
			// Build occupied-position list from principals and any guests already seated at the venue.
			std::vector<RE::NiPoint3> usedSpots;
			if (auto* pl = RE::PlayerCharacter::GetSingleton(); pl && pl->GetParentCell() == venueCell) usedSpots.push_back(pl->GetPosition());
			if (auto* off = Officiant(); off && off->GetParentCell() == venueCell) usedSpots.push_back(off->GetPosition());
			if (auto* lover = Fiance(); lover && lover->GetParentCell() == venueCell) usedSpots.push_back(lover->GetPosition());
			for (auto id : sitters) {
				if (auto* s = Ref(id); s && !s->IsDead() && !s->IsDisabled()) {
					if (IsSeatedOnValidSeat(s) &&
						std::min(Dist(s, m[3]), Dist(s, m[4])) < kGuestArrived) {
						usedSpots.push_back(s->GetPosition());
					}
				}
			}
			auto dist2D = [](const RE::NiPoint3& p, const RE::NiPoint3& q) { return std::hypot(p.x - q.x, p.y - q.y); };
			std::vector<bool> claimedSeats(seatSpots.size(), false);
			int placedGuests = 0;
			for (std::size_t gi = 0; gi < guests_.size(); ++gi) {
				const auto id = guests_[gi];
				auto* g = Ref(id);
				if (!g || g->IsDead() || g->IsDisabled()) continue;
				if (!playerClose && IsActiveFollower(g)) continue;
				if (g->IsInCombat() || g == dialogueSpeaker) {
					deferredPlace_.insert(id);
					continue;
				}
				const bool wasOnPrayer = evictedFromPrayer.contains(id);
				const bool alreadySeatedHere = IsSeatedOnValidSeat(g) &&
					std::min(Dist(g, m[3]), Dist(g, m[4])) < kGuestArrived;
				// Dinya and Briehl have their own reserved seats in the Temple of Mara.
				const bool templePriestInTemple = venue_ == 0 &&
					(id == Forms::Vanilla::DinyaRef || id == Forms::Vanilla::BriehlRef) &&
					g->GetParentCell() == venueCell;
				if (!alreadySeatedHere && (!templePriestInTemple || wasOnPrayer)) {
					auto* side = IsGuestSideA(gi) ? m[3] : m[4];
					const RE::NiPoint3 origin = side->GetPosition();
					RE::NiPoint3 dest = origin;
					bool pickedSpot = false;
					if (venueCell && venueCell->IsAttached()) {
						// Prefer an unclaimed reachable free chair first, then an unused floor marker.
						std::size_t bestIdx = seatSpots.size();
						float bestDist = 1e9f;
						for (std::size_t si = 0; si < seatSpots.size(); ++si) {
							if (claimedSeats[si]) continue;
							const auto& sp = seatSpots[si];
							bool taken = false;
							for (const auto& up : usedSpots) {
								if (dist2D(sp.pos, up) < 55.0f) { taken = true; break; }
							}
							if (taken) continue;
							const float d = dist2D(sp.pos, origin);
							if (d < bestDist) { bestDist = d; bestIdx = si; }
						}
						if (bestIdx < seatSpots.size()) {
							claimedSeats[bestIdx] = true;
							const auto& sp = seatSpots[bestIdx];
							const RE::NiPoint3 fwd{ std::sin(sp.heading), std::cos(sp.heading), 0.0f };
							const RE::NiPoint3 cand = SnapToGround(venueCell, sp.pos, sp.pos + fwd * 40.0f);
							dest = std::abs(cand.z - sp.pos.z) <= kMaxGroundHeightDelta ? cand : sp.pos;
							pickedSpot = true;
						} else {
							float bestGmDist = 1e9f;
							for (auto gmID : groundMarkers_) {
								auto* gm = RE::TESForm::LookupByID<RE::TESObjectREFR>(gmID);
								if (!gm) continue;
								const RE::NiPoint3 gp = gm->GetPosition();
								bool taken = false;
								for (const auto& up : usedSpots) {
									if (dist2D(gp, up) < 65.0f) { taken = true; break; }
								}
								if (taken) continue;
								const float d = dist2D(gp, origin);
								if (d < bestGmDist) { bestGmDist = d; dest = gp; pickedSpot = true; }
							}
						}
					}
					if (wasOnPrayer || g->GetParentCell() != venueCell) {
						g->MoveTo(side);
					}
					if (venueCell && venueCell->IsAttached() && pickedSpot) {
						g->SetPosition(dest, true);
						usedSpots.push_back(dest);
					}
					if (wasOnPrayer) {
						g->NotifyAnimationGraph("IdleForceDefaultState");
					}
					++placedGuests;
				}
				g->EvaluatePackage(true, wasOnPrayer);
				Native::EvaluateSoon(g->GetFormID());
			}
			for (auto id : sitters) Native::EvaluateSoon(id);
			logger::info("BeginGathering: placed {} guest(s) at own seats/floor spots (realSeats={}, floorMarkers={}, deferred={}, playerClose={})",
				placedGuests, venueRealSeats_, groundMarkers_.size(), deferredPlace_.size(), playerClose);
		}
		if (playerClose) {
			readyNotified_ = true;
			Notify("Your wedding is ready. Step up to the altar to begin the ceremony.");
		}
	}

	void Courtship::StartCeremony()
	{
		ClearPreviewOrbs();
		stage_ = Stage::kCeremony;
		ceremonyTime_ = 0.0f;
		altarWait_ = 0.0f;
		readyNotified_ = false;
		settleNotified_ = false;
		missingPrincipalNotified_ = false;
		officiantLastPos_ = {};
		officiantStuckTicks_ = 0;
		std::array<RE::TESObjectREFR*, 6> m{};
		if (ResolveVenue(venue_, m)) {
			auto ensureAlias = [](std::uint32_t a_slot, RE::TESObjectREFR* a_expected) {
				if (!a_expected) return;
				auto* al = AliasByID(Forms::Get().weddingQuest, a_slot);
				if (!al || al->GetReference() != a_expected) {
					Force(a_slot, a_expected);
				}
			};
			ensureAlias(Forms::Alias::Officiant, Officiant());
			ensureAlias(Forms::Alias::Lover, Fiance());
			ensureAlias(Forms::Alias::Center, m[0]);
			ensureAlias(Forms::Alias::OfficiantMarker, m[1]);
			ensureAlias(Forms::Alias::LoverMarker, m[2]);
			ensureAlias(Forms::Alias::SideA, m[3]);
			ensureAlias(Forms::Alias::SideB, m[4]);
			ensureAlias(Forms::Alias::PlayerSpot, m[5]);
			if (auto* officiant = Officiant(); officiant && Dist(officiant, m[1]) > 120.0f) {
				officiant->MoveTo(m[1]);
				officiant->EvaluatePackage(true, false);
			}
			if (auto* lover = Fiance(); lover && Dist(lover, m[2]) > 120.0f) {
				lover->MoveTo(m[2]);
				lover->EvaluatePackage(true, false);
			}
			if (auto* cell = m[0] ? m[0]->GetParentCell() : nullptr; cell && cell->IsAttached()) {
				for (auto id : ActiveSitters()) {
					auto* g = Ref(id);
					if (!g || !g->Is3DLoaded() || g->IsDead()) continue;
					if (IsSeatedOnValidSeat(g)) continue;
					const float minAltar = std::min({ Dist(g, m[0]), Dist(g, m[1]), Dist(g, m[2]), Dist(g, m[5]) });
					if (minAltar >= 120.0f) continue;
					auto* side = Dist(g, m[3]) <= Dist(g, m[4]) ? m[3] : m[4];
					const RE::NiPoint3 pg = g->GetPosition();
					const RE::NiPoint3 ps = side->GetPosition();
					const float dx = ps.x - pg.x;
					const float dy = ps.y - pg.y;
					const float len = std::hypot(dx, dy);
					if (len > 1.0f) {
						const RE::NiPoint3 desired{ pg.x + (dx / len) * 140.0f, pg.y + (dy / len) * 140.0f, pg.z };
						const RE::NiPoint3 snapped = SnapToGround(cell, pg, desired);
						if (std::abs(snapped.z - pg.z) <= kMaxGroundHeightDelta) {
							g->SetPosition(snapped, true);
						}
					}
					g->EvaluatePackage(true, false);
				}
			}
		}
		SetGlobal(Forms::Get().wedPhase, 2.0f);
		if (auto* q = Forms::Get().weddingQuest; !q || q->GetCurrentStageID() < Forms::Stage::Vows) {
			QuestStage(Forms::Stage::Vows);
		}
		Later(500ms, []() { Scene("Start"); });
		std::size_t sittingCount = 0, standingCount = 0, missingCount = 0;
		for (auto id : ActiveSitters()) {
			auto* g = Ref(id);
			if (!g || g->IsDead() || !m[3] || !m[4] || std::min(Dist(g, m[3]), Dist(g, m[4])) >= kGuestArrived) {
				++missingCount;
			} else {
				if (IsSeatedOnValidSeat(g)) ++sittingCount;
				else ++standingCount;
			}
		}
		logger::info("Ceremony starting: {} of {} guest(s) arrived after {:.0f} s (sitters: sitting={}, standing={}, missing={}; realSeats={}, floorMarkers={})",
			arrived_, guests_.size(), waited_, sittingCount, standingCount, missingCount, venueRealSeats_, groundMarkers_.size());
		Notify("The ceremony is about to begin. Join your betrothed at the altar.");
	}

	void Courtship::PutOff(const char* a_why)
	{
		Scene("Stop");
		SetGlobal(Forms::Get().wedPhase, 0.0f);
		ReleaseFollowerBehavior();
		ReleaseGuestPackages();
		RestorePrayerMarkers();
		const auto guestIds = guests_;
		for (auto id : guestIds) {
			Native::EvaluateSoon(id);
		}
		Later(500ms, [guestIds]() {
			for (auto id : guestIds) {
				if (auto* a = Ref(id); a && !a->IsDead()) {
					a->EvaluatePackage(true, false);
				}
			}
		});
		if (auto* off = Officiant(); off && Spouses::Get().IsSpouse(off->GetFormID())) {
			strippedHomeSpouses_.insert(off->GetFormID());
		}
		for (auto id : strippedHomeSpouses_) {
			if (Spouses::Get().IsSpouse(id)) Spouses::Get().ApplyHomeFor(id);
		}
		strippedHomeSpouses_.clear();
		// Keep ground markers until the next gathering (guests are released from SMM_WedPhase >= 1 packages while phase is 0).
		guestLastPos_.clear();
		guestStuckTicks_.clear();
		helpSitterState_.clear();
		sitterClock_ = 0.0f;
		ceremonySpouse_ = 0;
		const bool wasNotified = readyNotified_ || stage_ == Stage::kCeremony;
		stage_ = Stage::kArranged;
		waited_ = 0.0f;
		altarWait_ = 0.0f;
		readyNotified_ = false;
		settleNotified_ = false;
		gatheringCloseTriggered_ = false;
		missingPrincipalNotified_ = false;
		arrangedBlockLogged_ = false;
		debtHoldNotified_ = false;
		deferredPlace_.clear();
		strippedHomeSpouses_.clear();
		officiantLastPos_ = {};
		officiantStuckTicks_ = 0;
		logger::info("Wedding put off: {}", a_why);
		if (wasNotified) {
			Notify("The wedding was put off. Come back to the venue to try again.");
		}
	}

	bool Courtship::IsGuestSideA(std::size_t a_index) const
	{
		if (a_index < guestSlots_.size() && guestSlots_[a_index] != kInvalidSlot) {
			const auto slot = guestSlots_[a_index];
			if (std::ranges::find(Forms::Alias::WitnessA, slot) != std::end(Forms::Alias::WitnessA)) return true;
			if (std::ranges::find(Forms::Alias::WitnessB, slot) != std::end(Forms::Alias::WitnessB)) return false;
			if (slot >= Forms::Alias::GuestFirst && slot < Forms::Alias::GuestFirst + Forms::Alias::GuestCount) {
				return ((slot - Forms::Alias::GuestFirst) % 2) == 0;
			}
		}
		return (a_index % 2) == 0;
	}

	void Courtship::ApplyGuestPackages(bool a_skipFollowers, bool a_reset)
	{
		if (a_reset) ReleaseGuestPackages();
		if (guests_.empty()) return;
		auto& f = Forms::Get();
		const bool hasPU = Papyrus::HasPapyrusUtil();
		constexpr std::int32_t kWeddingGuestPri = 100;   // above Spouses.cpp sandbox (60/61) and other lower overrides

		std::size_t appliedNow = 0;
		for (std::size_t gi = 0; gi < guests_.size(); ++gi) {
			const auto id = guests_[gi];
			if (!a_reset && (guestSteered_.contains(id) || std::ranges::find(followerSteered_, id) != followerSteered_.end())) continue;
			auto* a = Ref(id);
			if (!a || a->IsDead() || a->IsDisabled()) continue;
			if (a_skipFollowers && IsActiveFollower(a)) continue;

			const bool sideA = IsGuestSideA(gi);
			if (hasPU) {
				auto* sitPkg = sideA ? f.guestSitAPkg : f.guestSitBPkg;
				auto* standPkg = sideA ? f.guestStandAPkg : f.guestStandBPkg;
				if (standPkg) Papyrus::CallStatic("ActorUtil", "AddPackageOverride", a, standPkg, kWeddingGuestPri - 1, 0);
				if (sitPkg) Papyrus::CallStatic("ActorUtil", "AddPackageOverride", a, sitPkg, kWeddingGuestPri, 0);
				guestSteered_.insert(id);
				++appliedNow;
			}
			Native::EvaluateSoon(id);
		}
		if (appliedNow > 0) {
			logger::info("Applied wedding sit/stand package overrides to {} guest(s) (total {})", appliedNow, guestSteered_.size());
		}
	}

	void Courtship::ReleaseGuestPackages()
	{
		if (guestSteered_.empty()) return;
		auto& f = Forms::Get();
		const bool hasPU = Papyrus::HasPapyrusUtil();
		for (auto id : guestSteered_) {
			if (auto* a = Ref(id)) {
				if (hasPU) {
					for (auto* pkg : { f.guestSitAPkg, f.guestSitBPkg, f.guestStandAPkg, f.guestStandBPkg }) {
						if (pkg) Papyrus::CallStatic("ActorUtil", "RemovePackageOverride", a, pkg);
					}
				}
				Native::EvaluateSoon(id);
			}
		}
		guestSteered_.clear();
	}

	void Courtship::ApplyFollowerBehavior(const std::array<RE::TESObjectREFR*, 6>& a_m, bool a_reset)
	{
		if (a_reset) ReleaseFollowerBehavior();
		const int mode = Config().weddingFollowerBehavior;
		if (mode <= 0) return;

		auto& f = Forms::Get();
		auto* pl = RE::ProcessLists::GetSingleton();
		if (!pl) return;
		const RE::FormID offID = Officiant() ? Officiant()->GetFormID() : 0;

		std::vector<RE::Actor*> activeFollowers;
		for (auto& h : pl->highActorHandles) {
			auto a = h.get();
			if (!a || a->IsPlayerRef() || a->IsDead() || a->IsDisabled() || a->IsInCombat()) continue;
			const auto id = a->GetFormID();
			if (id == fiance_ || id == receptionSpouse_ || id == ceremonySpouse_ || id == offID) continue;
			if (!a_reset && std::ranges::find(followerSteered_, id) != followerSteered_.end()) continue;
			if (!a_reset && mode == 2 && Dist(a.get(), a_m[0]) >= kStartDistance) continue;
			if (IsActiveFollower(a.get())) activeFollowers.push_back(a.get());
		}
		if (activeFollowers.empty()) return;

		const bool hasPU = Papyrus::HasPapyrusUtil();
		constexpr std::int32_t kWeddingFollowerPri = 100;   // PapyrusUtil clamps priority to 0-100; sit=100, stand=99

		if (mode == 1) {
			// Sit as guests: place active followers into free Guest aliases (so SFF yields automatically)
			// and apply a high-priority sit override for non-SFF / compat-off followers.
			std::unordered_set<std::uint32_t> usedSlots;
			for (auto s : guestSlots_) {
				if (s != kInvalidSlot) usedSlots.insert(s);
			}
			for (auto s : followerSlots_) {
				if (s != 0) usedSlots.insert(s);
			}
			std::uint32_t nextSlot = Forms::Alias::GuestFirst;
			const std::uint32_t endSlot = Forms::Alias::GuestFirst + Forms::Alias::GuestCount;
			std::size_t sideIdx = followerSteered_.size();

			auto slotOccupied = [&](std::uint32_t a_slot) {
				if (usedSlots.contains(a_slot)) return true;
				if (auto* refAlias = AliasByID(f.weddingQuest, a_slot)) {
					if (refAlias->GetActorReference() != nullptr) return true;
				}
				return false;
			};

			std::vector<RE::FormID> newlySteered;
			auto hasLiveWeddingAlias = [&](RE::Actor* a_actor) {
				if (!a_actor || !f.weddingQuest) return false;
				for (std::uint32_t s : Forms::Alias::WitnessA) {
					if (auto* al = AliasByID(f.weddingQuest, s); al && al->GetActorReference() == a_actor) return true;
				}
				for (std::uint32_t s : Forms::Alias::WitnessB) {
					if (auto* al = AliasByID(f.weddingQuest, s); al && al->GetActorReference() == a_actor) return true;
				}
				for (std::uint32_t s = Forms::Alias::GuestFirst; s < endSlot; ++s) {
					if (auto* al = AliasByID(f.weddingQuest, s); al && al->GetActorReference() == a_actor) return true;
				}
				return false;
			};
			for (auto* a : activeFollowers) {
				const auto id = a->GetFormID();
				std::uint32_t slot = 0;
				if (!hasLiveWeddingAlias(a)) {
					while (nextSlot < endSlot && slotOccupied(nextSlot)) ++nextSlot;
					if (nextSlot < endSlot) {
						slot = nextSlot++;
						usedSlots.insert(slot);
						Force(slot, a);
						SetRank(a, f.guestFaction, 0);
					}
				}
				const bool sideA = slot != 0 ? (((slot - Forms::Alias::GuestFirst) % 2) == 0) : ((sideIdx++ % 2) == 0);
				if (hasPU && !guestSteered_.contains(id)) {
					auto* sitPkg = sideA ? f.guestSitAPkg : f.guestSitBPkg;
					auto* standPkg = sideA ? f.guestStandAPkg : f.guestStandBPkg;
					if (standPkg) Papyrus::CallStatic("ActorUtil", "AddPackageOverride", a, standPkg, kWeddingFollowerPri - 1, 0);
					if (sitPkg) Papyrus::CallStatic("ActorUtil", "AddPackageOverride", a, sitPkg, kWeddingFollowerPri, 0);
				}
				followerSteered_.push_back(id);
				followerSlots_.push_back(slot);
				newlySteered.push_back(id);
				Native::EvaluateSoon(id);
			}
			// Re-evaluate twice after SFF's 1 s yield tick has stripped its follow/sandbox overrides.
			for (auto delay : { 1500ms, 3000ms }) {
				Later(delay, [newlySteered]() {
					for (auto id : newlySteered) {
						if (auto* a = Ref(id); a && a->Is3DLoaded() && !a->IsDead()) {
							a->EvaluatePackage(true, false);
						}
					}
				});
			}
			logger::info("Wedding follower behavior (Sit as guests): steered {} active follower(s) (total {})",
				activeFollowers.size(), followerSteered_.size());
			return;
		}

		// mode == 2: Wait outside / at a distance.
		auto* cell = a_m[0] ? a_m[0]->GetParentCell() : nullptr;
		RE::TESObjectREFR* outsideTarget = nullptr;
		if (cell && cell->IsInteriorCell()) {
			const auto access = InspectVenueAccess(cell);
			if (!access.exteriorDoors.empty()) {
				outsideTarget = access.exteriorDoors.front().exteriorDoor;
			} else if (!access.allCheckedDoors.empty()) {
				outsideTarget = access.allCheckedDoors.front().exteriorDoor;
			}
		}

		const RE::NiPoint3 center = a_m[0]->GetPosition();
		const RE::NiPoint3 mid = (a_m[3]->GetPosition() + a_m[4]->GetPosition()) * 0.5f;
		RE::NiPoint3 back{ mid.x - center.x, mid.y - center.y, 0.0f };
		if (const float len = std::hypot(back.x, back.y); len > 10.0f) {
			back.x /= len;
			back.y /= len;
		} else {
			const float ang = a_m[0]->GetAngleZ();
			back = { -std::sin(ang), -std::cos(ang), 0.0f };
		}
		const RE::NiPoint3 right{ back.y, -back.x, 0.0f };

		std::unordered_set<std::uint32_t> usedWaitSlots;
		for (auto s : followerSlots_) {
			if (s >= Forms::Alias::FollowerWaitFirst &&
				s < Forms::Alias::FollowerWaitFirst + Forms::Alias::FollowerWaitCount) {
				usedWaitSlots.insert(s);
			}
		}
		const std::uint32_t waitStart = Forms::Alias::FollowerWaitFirst;
		const std::uint32_t waitEnd = Forms::Alias::FollowerWaitFirst + Forms::Alias::FollowerWaitCount;
		auto waitSlotOccupied = [&](std::uint32_t a_slot) {
			if (usedWaitSlots.contains(a_slot)) return true;
			if (auto* refAlias = AliasByID(f.weddingQuest, a_slot)) {
				if (refAlias->GetActorReference() != nullptr) return true;
			}
			return false;
		};
		std::uint32_t nextWaitSlot = waitStart;
		std::vector<RE::FormID> newlyMoved;
		for (auto* a : activeFollowers) {
			while (nextWaitSlot < waitEnd && waitSlotOccupied(nextWaitSlot)) ++nextWaitSlot;
			if (nextWaitSlot >= waitEnd) break;
			const auto id = a->GetFormID();
			// If this follower was also in the invited guest list, clear their guest alias and sit overrides.
			if (auto it = std::ranges::find(guests_, id); it != guests_.end()) {
				const auto gi = static_cast<std::size_t>(std::distance(guests_.begin(), it));
				if (gi < guestSlots_.size()) {
					if (guestSlots_[gi] != kInvalidSlot) ClearAlias(guestSlots_[gi]);
					guestSlots_.erase(guestSlots_.begin() + static_cast<std::ptrdiff_t>(gi));
				}
				if (gi < guestNames_.size()) guestNames_.erase(guestNames_.begin() + static_cast<std::ptrdiff_t>(gi));
				guests_.erase(it);
				SetRank(a, f.guestFaction, -1);
			}
			if (guestSteered_.erase(id) > 0 && hasPU) {
				for (auto* pkg : { f.guestSitAPkg, f.guestSitBPkg, f.guestStandAPkg, f.guestStandBPkg }) {
					if (pkg) Papyrus::CallStatic("ActorUtil", "RemovePackageOverride", a, pkg);
				}
			}
			const std::uint32_t slot = nextWaitSlot++;
			usedWaitSlots.insert(slot);
			const std::uint32_t waitIdx = slot - waitStart;
			Force(slot, a);
			if (hasPU && f.followerWaitPkg) {
				Papyrus::CallStatic("ActorUtil", "AddPackageOverride", a, f.followerWaitPkg, kWeddingFollowerPri, 0);
			}
			if (outsideTarget) {
				a->MoveTo(outsideTarget);
			} else if (cell) {
				const float lat = (static_cast<float>(waitIdx % 5) - 2.0f) * 90.0f;
				const float baseDepth = 1050.0f + static_cast<float>(waitIdx / 5) * 110.0f;
				const float tryDepths[] = { baseDepth, baseDepth - 250.0f, baseDepth - 450.0f, baseDepth + 200.0f };
				const float tryLats[] = { lat, lat + 160.0f, lat - 160.0f };
				RE::NiPoint3 chosen = SnapToGround(cell, center, center + back * baseDepth + right * lat);
				bool foundSafe = std::abs(chosen.z - center.z) <= kMaxWaitOutsideHeightDelta;
				if (!foundSafe) {
					for (float d : tryDepths) {
						for (float lOff : tryLats) {
							const RE::NiPoint3 desired = center + back * d + right * lOff;
							const RE::NiPoint3 snapped = SnapToGround(cell, center, desired);
							if (std::abs(snapped.z - center.z) <= kMaxWaitOutsideHeightDelta) {
								chosen = snapped;
								foundSafe = true;
								break;
							}
						}
						if (foundSafe) break;
					}
				}
				if (!foundSafe) {
					const float clampedZ = std::clamp(chosen.z, center.z - kMaxWaitOutsideHeightDelta, center.z + kMaxWaitOutsideHeightDelta);
					logger::warn("Wait outside: no ground within {:.0f} units Z of altar for {}; clamping Z {:.1f} -> {:.1f}",
						kMaxWaitOutsideHeightDelta, RefLabel(a), chosen.z, clampedZ);
					chosen.z = clampedZ;
				}
				a->SetPosition(chosen, true);
			}
			followerSteered_.push_back(id);
			followerSlots_.push_back(slot);
			newlyMoved.push_back(id);
			Native::EvaluateSoon(id);
		}
		Later(1500ms, [newlyMoved = std::move(newlyMoved)]() {
			for (auto id : newlyMoved) {
				if (auto* a = Ref(id); a && a->Is3DLoaded() && !a->IsDead()) {
					a->EvaluatePackage(true, false);
				}
			}
		});
		logger::info("Wedding follower behavior (Wait outside/distance): moved {} active follower(s) (total {}, {})",
			activeFollowers.size(), followerSteered_.size(), outsideTarget ? "outside load door" : "behind venue");
	}

	void Courtship::ReleaseFollowerBehavior()
	{
		if (followerSteered_.empty() && followerSlots_.empty()) return;
		auto& f = Forms::Get();
		const bool hasPU = Papyrus::HasPapyrusUtil();
		for (std::size_t i = 0; i < followerSteered_.size(); ++i) {
			const auto id = followerSteered_[i];
			const auto slot = i < followerSlots_.size() ? followerSlots_[i] : 0u;
			if (slot != 0) ClearAlias(slot);
			if (auto* a = Ref(id)) {
				if (hasPU) {
					for (auto* pkg : { f.guestSitAPkg, f.guestSitBPkg, f.guestStandAPkg, f.guestStandBPkg, f.followerWaitPkg }) {
						if (pkg) Papyrus::CallStatic("ActorUtil", "RemovePackageOverride", a, pkg);
					}
				}
				if (slot >= Forms::Alias::GuestFirst && slot < Forms::Alias::GuestFirst + Forms::Alias::GuestCount &&
					std::ranges::find(guests_, id) == guests_.end()) {
					SetRank(a, f.guestFaction, -1);
				}
				Native::EvaluateSoon(id);
			}
		}
		followerSteered_.clear();
		followerSlots_.clear();
	}

	void Courtship::ReleaseGuests()
	{
		auto& f = Forms::Get();
		for (auto id : guests_) {
			if (auto* a = Ref(id)) SetRank(a, f.guestFaction, -1);
		}
		guests_.clear();
		guestSlots_.clear();
		guestNames_.clear();
		followerSteered_.clear();
		followerSlots_.clear();
	}

	void Courtship::FinishCeremony(bool a_married)
	{
		std::scoped_lock l(lock_);
		auto& f = Forms::Get();
		auto* lover = Fiance();
		if (!lover || stage_ < Stage::kArranged) return;
		QuestStage(a_married ? Forms::Stage::Married : Forms::Stage::WalkedOut);
		if (a_married) Objective(20, true);
		SetRank(lover, f.fianceFaction, -1);
		if (a_married) {
			const std::int32_t lockedGold = arrangementGold_;
			arrangementGold_ = -1;
			Spouses::Get().Marry(lover, true, lockedGold);
			if (f.bondOfMatrimony) {
				if (auto* player = RE::PlayerCharacter::GetSingleton()) {
					player->AddObjectToContainer(f.bondOfMatrimony, nullptr, 1, nullptr);
					Native::PlayPickupSound(f.bondOfMatrimony);
				}
				if (ItemCount(lover, f.bondOfMatrimony) == 0) {
					lover->AddObjectToContainer(f.bondOfMatrimony, nullptr, 1, nullptr);
				}
				if (auto* em = RE::ActorEquipManager::GetSingleton()) {
					em->EquipObject(lover, f.bondOfMatrimony);
				}
				logger::info("Gave Bonds of Matrimony to player and {}", lover->GetDisplayFullName());
			}
			receptionSpouse_ = lover->GetFormID();
			ceremonySpouse_ = receptionSpouse_;
			fiance_ = 0;
			permission_ = false;
			stage_ = Stage::kReception;
			receptionTime_ = 0.0f;
			closingSpeechDone_ = false;
			receptionCelebrated_ = false;
			SyncGlobals();
			for (auto id : guests_) Native::EvaluateSoon(id);
			Notify("Congratulations! You exchanged Bonds of Matrimony. Talk to your spouse to choose your home, or speak with your guests.");
			return;
		}
		SetRelationshipRank(lover, 0);
		Notify(fmt::format("You walked out on your wedding with {}.", lover->GetDisplayFullName()));
		const auto guestIds = guests_;
		SetGlobal(f.wedPhase, 0.0f);
		ReleaseFollowerBehavior();
		ReleaseGuestPackages();
		RestorePrayerMarkers();
		if (auto* off = Officiant(); off && Spouses::Get().IsSpouse(off->GetFormID())) {
			strippedHomeSpouses_.insert(off->GetFormID());
		}
		for (auto id : strippedHomeSpouses_) {
			if (Spouses::Get().IsSpouse(id)) Spouses::Get().ApplyHomeFor(id);
		}
		strippedHomeSpouses_.clear();
		ReleaseGuests();
		guestLastPos_.clear();
		guestStuckTicks_.clear();
		helpSitterState_.clear();
		sitterClock_ = 0.0f;
		ceremonySpouse_ = 0;
		fiance_ = 0;
		arrangementGold_ = -1;
		debtHoldNotified_ = false;
		stage_ = Stage::kNone;
		deferredPlace_.clear();
		permission_ = false;
		officiant_ = 0;
		SyncGlobals();
		// Let the last line finish, then end the scene and the quest (never call CompleteQuest on a repeatable quest),
		// re-evaluate guests after the quest stops, and remove ground markers after they stand up.
		Later(6000ms, [guestIds]() {
			Scene("Stop");
			QuestStage(Forms::Stage::Done);
			Later(1000ms, [guestIds]() {
				StopWeddingQuest();
				Courtship::Get().CleanupGroundMarkers(true, guestIds);
			});
		});
	}

	void Courtship::OnReceptionSpouseMoved(RE::FormID a_spouse)
	{
		std::scoped_lock l(lock_);
		if (stage_ != Stage::kReception || receptionSpouse_ != a_spouse) return;
		ClearAlias(Forms::Alias::Lover);
		ceremonySpouse_ = a_spouse;
		receptionSpouse_ = 0;
		Native::EvaluateSoon(a_spouse);
		RefreshStatus();
	}

	void Courtship::EndReception()
	{
		RE::FormID sp = 0;
		std::unordered_set<RE::FormID> restoreSpouses;
		std::vector<RE::FormID> guestIds;
		{
			std::scoped_lock l(lock_);
			if (stage_ != Stage::kReception) return;
			Scene("Stop");
			SetGlobal(Forms::Get().wedPhase, 0.0f);
			QuestStage(Forms::Stage::Done);
			guestIds = guests_;
			restoreSpouses = std::move(strippedHomeSpouses_);
			strippedHomeSpouses_.clear();
			if (auto* off = Officiant(); off && Spouses::Get().IsSpouse(off->GetFormID())) {
				restoreSpouses.insert(off->GetFormID());
			}
			ReleaseFollowerBehavior();
			ReleaseGuestPackages();
			ReleaseGuests();
			RestorePrayerMarkers();
			CleanupGroundMarkers(true, guestIds);
			guestLastPos_.clear();
			guestStuckTicks_.clear();
			helpSitterState_.clear();
			sitterClock_ = 0.0f;
			sp = receptionSpouse_;
			receptionSpouse_ = 0;
			ceremonySpouse_ = 0;
			officiant_ = 0;
			stage_ = Stage::kNone;
			deferredPlace_.clear();
			receptionTime_ = 0.0f;
			closingSpeechDone_ = false;
			receptionCelebrated_ = false;
			SyncGlobals();
		}
		Later(1000ms, [guestIds]() {
			StopWeddingQuest();
			for (auto id : guestIds) Native::EvaluateSoon(id);
		});
		if (sp) Spouses::Get().ApplyHomeFor(sp);
		for (auto id : restoreSpouses) {
			if (id != sp && Spouses::Get().IsSpouse(id)) Spouses::Get().ApplyHomeFor(id);
		}
		logger::info("Wedding reception ended");
	}

	void Courtship::ClearEngagement(bool a_notify)
	{
		std::scoped_lock l(lock_);
		auto* a = Ref(fiance_);
		if (stage_ >= Stage::kGathering) Scene("Stop");
		SetGlobal(Forms::Get().wedPhase, 0.0f);
		if (a) SetRank(a, Forms::Get().fianceFaction, -1);
		if (a_notify && a) Notify(fmt::format("Your engagement to {} is called off.", a->GetDisplayFullName()));
		for (auto id : guests_) Native::EvaluateSoon(id);
		ReleaseFollowerBehavior();
		ReleaseGuestPackages();
		RestorePrayerMarkers();
		if (auto* off = Officiant(); off && Spouses::Get().IsSpouse(off->GetFormID())) {
			strippedHomeSpouses_.insert(off->GetFormID());
		}
		for (auto id : strippedHomeSpouses_) {
			if (Spouses::Get().IsSpouse(id)) Spouses::Get().ApplyHomeFor(id);
		}
		strippedHomeSpouses_.clear();
		ReleaseGuests();
		StopWeddingQuest();
		CleanupGroundMarkers(true);
		guestLastPos_.clear();
		helpSitterState_.clear();
		sitterClock_ = 0.0f;
		ceremonySpouse_ = 0;
		fiance_ = 0;
		arrangementGold_ = -1;
		debtHoldNotified_ = false;
		stage_ = Stage::kNone;
		deferredPlace_.clear();
		SyncGlobals();
	}

	void Courtship::AddAmulet()
	{
		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !f.amuletOfMara) return;
		player->AddObjectToContainer(f.amuletOfMara, nullptr, 1, nullptr);
		Native::PlayPickupSound(f.amuletOfMara);
		Notify("Amulet of Mara added to your inventory.");
	}

	void Courtship::Update(float a_dt)
	{
		std::scoped_lock l(lock_);
		auto* player = RE::PlayerCharacter::GetSingleton();
		const float dt = std::clamp(a_dt, 0.0f, 2.0f);
		auto crossedInterval = [](float a_prev, float a_cur, float a_interval) {
			return a_cur > a_prev &&
			       static_cast<int>(a_prev / a_interval) != static_cast<int>(a_cur / a_interval);
		};

		if (fiance_) {
			auto* a = Ref(fiance_);
			if (!a || a->IsDead()) {
				if (a) Notify(fmt::format("Your betrothed, {}, has died.", a->GetDisplayFullName()));
				ClearEngagement(false);
			}
		}
		{
			auto& f = Forms::Get();
			auto* fin = FinSpouse(f.fin);
			const int rmStage = f.marriage && Running(f.marriage) ? f.marriage->GetCurrentStageID() : 0;
			const bool vanillaArranged = !fin && ((rmStage >= 30 && rmStage < 100) ||
				(f.wedding && Running(f.wedding) && f.wedding->GetCurrentStageID() < 100));
			if (vanillaArranged) {
				if (vanillaArrangementGold_ < 0 && player && f.gold) {
					vanillaArrangementGold_ = ItemCount(player, f.gold);
					logger::info("Locked annulment base gold at vanilla wedding arrangement: {} gold", vanillaArrangementGold_);
				}
			} else if (!fin && rmStage < 30 && (!f.wedding || !Running(f.wedding))) {
				vanillaArrangementGold_ = -1;
			}
		}
		SyncGlobals();
		RetryPendingGroundCleanup();
		RetryPendingOrbCleanup();
		RetryPendingPrayerRestore();
		if (!previewOrbs_.empty()) {
			previewTimer_ -= dt;
			bool leftPreview = !player;
			if (player) {
				if (previewIsInterior_) {
					const RE::FormID curCell = player->GetParentCell() ? player->GetParentCell()->GetFormID() : 0;
					leftPreview = curCell != previewCell_;
				} else {
					auto* pCell = player->GetParentCell();
					auto* pWorld = player->GetWorldspace();
					leftPreview = !pCell || pCell->IsInteriorCell() || !pWorld ||
						pWorld->GetFormID() != previewWorld_ ||
						player->GetPosition().GetDistance(previewCenter_) > kLeaveDistance;
				}
			}
			if (previewTimer_ <= 0.0f || leftPreview) {
				ClearPreviewOrbs();
			}
		}
		if (!player || stage_ < Stage::kArranged) return;

		std::array<RE::TESObjectREFR*, 6> m{};
		if (!ResolveVenue(venue_, m)) {
			if (stage_ == Stage::kReception) {
				receptionTime_ += dt;
				if (!closingSpeechDone_ && receptionTime_ >= 12.0f) {
					closingSpeechDone_ = true;
					Scene("Stop");
				}
				if (receptionTime_ >= 15.0f) {
					logger::warn("Wedding reception: venue markers unresolved after {:.0f} s, ending reception", receptionTime_);
					EndReception();
				}
			}
			return;
		}
		auto* venueCell = m[0] ? m[0]->GetParentCell() : nullptr;
		const bool isInteriorVenue = venueCell && venueCell->IsInteriorCell();
		const float leaveDist = isInteriorVenue ? kLeaveDistance : kOutdoorLeaveDistance;
		const float playerDist = Dist(player, m[0]);

		switch (stage_) {
		case Stage::kArranged:
			if (GameDaysPassed() >= ceremonyDay_) {
				const float rawDist = (!venueCell && m[0] && player->GetWorldspace() && m[0]->GetWorldspace() == player->GetWorldspace())
					? player->GetPosition().GetDistance(m[0]->GetPosition())
					: playerDist;
				const bool playerAtVenue = isInteriorVenue
					? (player->GetParentCell() == venueCell && playerDist < kLeaveDistance)
					: (rawDist < kOutdoorStartDistance);
				if (playerAtVenue) {
					if (Divorce::Get().HasOpenDebt()) {
						if (!debtHoldNotified_) {
							debtHoldNotified_ = true;
							Notify(fmt::format("Your wedding is on hold. {}", Divorce::Get().DebtBlockSummary()));
						}
					} else if (venueCell && venueCell->IsAttached() && !PlayerBusy()) {
						arrangedBlockLogged_ = false;
						debtHoldNotified_ = false;
						BeginGathering();
					} else if (!arrangedBlockLogged_ && (!venueCell || !venueCell->IsAttached())) {
						arrangedBlockLogged_ = true;
						logger::info("Due wedding not starting despite player in range (dist={:.0f}, interior={}, venueCell={:08X}, attached={}, playerCell={:08X}, busy={})",
							rawDist, isInteriorVenue, venueCell ? venueCell->GetFormID() : 0,
							venueCell && venueCell->IsAttached(),
							player->GetParentCell() ? player->GetParentCell()->GetFormID() : 0,
							PlayerBusy());
					}
				} else {
					arrangedBlockLogged_ = false;
					debtHoldNotified_ = false;
				}
			}
			break;
		case Stage::kGathering:
			{
				if (playerDist > leaveDist) {
					PutOff("player left the venue");
					break;
				}
				const bool playerClose = isInteriorVenue || playerDist < kStartDistance;
				waited_ += dt;
				if (!deferredPlace_.empty()) {
					PlaceDeferredParty(m);
				}
				if (playerClose) {
					if (!gatheringCloseTriggered_) {
						gatheringCloseTriggered_ = true;
						ApplyFollowerBehavior(m, true);
						ApplyGuestPackages(false, false);
						if (!readyNotified_) {
							readyNotified_ = true;
							Notify("Your wedding is ready. Step up to the altar to begin the ceremony.");
						}
					}
					const float prevSitterClock = sitterClock_;
					sitterClock_ += dt;
					if (crossedInterval(prevSitterClock, sitterClock_, 2.0f)) {
						// Catch active followers who finished transitioning through the load door after BeginGathering().
						ApplyFollowerBehavior(m, false);
					}
					if (crossedInterval(prevSitterClock, sitterClock_, 5.0f)) {
						SpreadJammedGuests(m);
					}
					if (crossedInterval(prevSitterClock, sitterClock_, 3.0f)) {
						HelpUnseatedSitters(m);
					}
					if (crossedInterval(prevSitterClock, sitterClock_, 10.0f)) {
						LogUnseatedSitters(m, "gathering");
					}
				}
				const auto sitters = ActiveSitters();
				const std::size_t totalSitters = sitters.size();
				if (totalSitters > groundMarkersTargetSitters_ && totalSitters > venueRealSeats_ + groundMarkers_.size()) {
					groundMarkersTargetSitters_ = totalSitters;
					const std::size_t before = groundMarkers_.size();
					const std::size_t needed = totalSitters - venueRealSeats_ + 2;
					PlaceGroundSitMarkers(m, needed);
					if (groundMarkers_.size() > before) {
						for (auto id : sitters) {
							if (auto* g = Ref(id); g && g->Is3DLoaded()) {
								if (!IsSeatedOnValidSeat(g)) {
									g->EvaluatePackage(true, false);
								}
							}
						}
					}
				}
				int n = 0;
				for (auto id : guests_) {
					auto* g = Ref(id);
					if (g && std::min(Dist(g, m[3]), Dist(g, m[4])) < kGuestArrived) ++n;
				}
				arrived_ = n;

				// Step up to the altar to start the ceremony; do a brief settle check (capped at 20s for guests)
				// so the officiant and fiance are loaded in place and most guests are seated.
				const float altarDist = std::min(Dist(player, m[5]), Dist(player, m[0]));
				if (altarDist < kAltarStartDist) {
					if (!PlayerBusy()) {
						auto* off = Officiant();
						auto* lover = Fiance();
						auto* dialogueSpeaker = CurrentDialogueSpeaker();
						const bool offReady = off && !off->IsDead() && off->Is3DLoaded() && Dist(off, m[1]) < kInPlace;
						const bool loverReady = lover && !lover->IsDead() && lover->Is3DLoaded() && Dist(lover, m[2]) < kInPlace;
						std::size_t arrivedSitters = 0;
						std::size_t seatedSitters = 0;
						for (auto id : sitters) {
							auto* g = Ref(id);
							if (!g || g->IsDead() || !g->Is3DLoaded()) continue;
							if (std::min(Dist(g, m[3]), Dist(g, m[4])) >= kGuestArrived) continue;
							++arrivedSitters;
							if (IsSeatedOnValidSeat(g)) ++seatedSitters;
						}
						const bool guestsSettled = arrivedSitters == 0 ||
							(seatedSitters * 4 >= arrivedSitters * 3) ||
							(arrivedSitters - seatedSitters <= 1);

						if (offReady && loverReady && waited_ >= 2.0f && (guestsSettled || altarWait_ >= kSettleMaxWait)) {
							if (altarWait_ >= kSettleMaxWait && !guestsSettled) {
								logger::info("Altar guest settle cap ({:.0f}s) reached: seated={}/{}",
									kSettleMaxWait, seatedSitters, arrivedSitters);
							}
							StartCeremony();
						} else {
							altarWait_ += dt;
							if (!offReady && off && !off->IsDead() && !off->IsInCombat() && off != dialogueSpeaker && Dist(off, m[1]) >= kInPlace) {
								off->MoveTo(m[1]);
								off->EvaluatePackage(true, false);
							}
							if (!loverReady && lover && !lover->IsDead() && !lover->IsInCombat() && lover != dialogueSpeaker && Dist(lover, m[2]) >= kInPlace) {
								lover->MoveTo(m[2]);
								lover->EvaluatePackage(true, false);
							}
							if ((!offReady || !loverReady) && altarWait_ >= kSettleMaxWait) {
								if (!missingPrincipalNotified_) {
									missingPrincipalNotified_ = true;
									logger::warn("Altar wait cap ({:.0f}s) reached with missing principal(s): offReady={} (dead={}, loaded={}, dist={:.0f}) loverReady={} (dead={}, loaded={}, dist={:.0f})",
										kSettleMaxWait,
										offReady, !off || off->IsDead(), off && off->Is3DLoaded(), off ? Dist(off, m[1]) : 1e9f,
										loverReady, !lover || lover->IsDead(), lover && lover->Is3DLoaded(), lover ? Dist(lover, m[2]) : 1e9f);
									if (!offReady && !loverReady) {
										Notify("Cannot start the ceremony yet: the officiant and your betrothed are not at the altar.");
									} else if (!offReady) {
										if (!off || off->IsDead()) {
											Notify("Cannot start the ceremony: the officiant is unavailable. Choose another officiant in the wedding planner.");
										} else {
											Notify(fmt::format("Cannot start the ceremony yet: {} (officiant) is not at the altar.", off->GetDisplayFullName()));
										}
									} else {
										Notify(fmt::format("Cannot start the ceremony yet: {} is not at the altar.", lover ? lover->GetDisplayFullName() : "your betrothed"));
									}
								}
							} else if (!settleNotified_) {
								settleNotified_ = true;
								if (!offReady || !loverReady) {
									Notify("Waiting for the officiant and your betrothed to take their places at the altar...");
								} else {
									Notify("Waiting a moment for your guests to take their seats...");
								}
							}
						}
					}
				} else {
					altarWait_ = 0.0f;
					settleNotified_ = false;
					missingPrincipalNotified_ = false;
				}
			}
			break;
		case Stage::kCeremony:
			{
				const float prevCeremonyTime = ceremonyTime_;
				ceremonyTime_ += dt;
				sitterClock_ += dt;
				if (playerDist > leaveDist) {
					PutOff("player left during the ceremony");
					break;
				}
				if (!deferredPlace_.empty()) {
					PlaceDeferredParty(m);
				}
				if (crossedInterval(prevCeremonyTime, ceremonyTime_, 3.0f)) {
					ApplyFollowerBehavior(m, false);
				}
				if (crossedInterval(prevCeremonyTime, ceremonyTime_, 4.0f)) {
					HelpUnseatedSitters(m);
				}
				if (crossedInterval(prevCeremonyTime, ceremonyTime_, 10.0f)) {
					LogUnseatedSitters(m, "ceremony");
				}
				if (crossedInterval(prevCeremonyTime, ceremonyTime_, 4.0f) && !PlayerBusy()) {
					auto* officiant = Officiant();
					auto* lover = Fiance();
					const bool atVows = officiant && (officiant->GetCurrentPackage() == Forms::Get().forceGreetPkg || ceremonyTime_ >= 70.0f);
					// Prevent officiant or fiancé from wandering/walking out of the venue during the ceremony speech.
					if (!atVows && officiant && !officiant->IsDead() && Dist(officiant, m[1]) > 350.0f) {
						officiant->MoveTo(m[1]);
						officiant->EvaluatePackage(true, false);
						logger::info("Returned drifting officiant {} to altar marker", RefLabel(officiant));
					}
					if (lover && !lover->IsDead() && Dist(lover, m[2]) > 350.0f) {
						lover->MoveTo(m[2]);
						lover->EvaluatePackage(true, false);
						logger::info("Returned drifting fiancé {} to altar marker", RefLabel(lover));
					}
					if (atVows && officiant->Is3DLoaded() && !officiant->IsDead() && Dist(officiant, player) > 220.0f) {
						const auto curPos = officiant->GetPosition();
						if (officiantStuckTicks_ > 0 && curPos.GetDistance(officiantLastPos_) < 15.0f) {
							++officiantStuckTicks_;
						} else {
							officiantStuckTicks_ = 1;
						}
						officiantLastPos_ = curPos;
						if (officiantStuckTicks_ >= 3) {
							officiantStuckTicks_ = 0;
							auto* cell = player->GetParentCell();
							const float a = player->GetAngleZ();
							const RE::NiPoint3 fwd{ std::sin(a), std::cos(a), 0.0f };
							const RE::NiPoint3 ppos = player->GetPosition();
							const RE::NiPoint3 desired = ppos + fwd * 110.0f;
							RE::NiPoint3 snapped = cell ? SnapToGround(cell, ppos, desired) : desired;
							if (std::abs(snapped.z - ppos.z) > kMaxGroundHeightDelta) {
								snapped = m[1]->GetPosition();
							}
							officiant->SetPosition(snapped, true);
							officiant->EvaluatePackage(true, false);
							logger::info("Rescued stuck officiant {} near player for ceremony ForceGreet", RefLabel(officiant));
						}
					} else {
						officiantStuckTicks_ = 0;
					}
				}
			}
			break;
		case Stage::kReception:
			{
				const float prevReceptionTime = receptionTime_;
				receptionTime_ += dt;
				sitterClock_ += dt;
				if (crossedInterval(prevReceptionTime, receptionTime_, 3.0f)) {
					ApplyFollowerBehavior(m, false);
				}
				if (crossedInterval(prevReceptionTime, receptionTime_, 4.0f)) {
					HelpUnseatedSitters(m);
				}
				if (crossedInterval(prevReceptionTime, receptionTime_, 10.0f)) {
					LogUnseatedSitters(m, "reception");
				}
				if (!receptionCelebrated_ && receptionTime_ >= 3.0f && !PlayerBusy()) {
					receptionCelebrated_ = true;
					const auto& idles = Forms::Get().cheerIdles;
					if (!idles.empty()) {
						std::size_t idx = 0;
						for (auto id : guests_) {
							auto* g = Ref(id);
							if (!g || !g->Is3DLoaded() || g->IsDead() || Dist(g, player) > 1500.0f) continue;
							auto* st = g->AsActorState();
							if (st && st->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) continue;
							Papyrus::CallMethod(g, "Actor", "PlayIdle", idles[idx++ % idles.size()]);
						}
					}
				}
				if (!closingSpeechDone_ && receptionTime_ >= 12.0f) {
					closingSpeechDone_ = true;
					Scene("Stop");
				}
				if (playerDist > leaveDist) {
					EndReception();
				}
			}
			break;
		default:
			break;
		}
	}

	// ------------------------------------------------------------------ venue power

	void Courtship::OnSpellCast(RE::FormID a_spell)
	{
		auto* p = Forms::Get().venuePower;
		if (p && a_spell == p->GetFormID()) MarkVenue();
	}

	void Courtship::MarkVenue()
	{
		std::scoped_lock l(lock_);
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* marker = RE::TESForm::LookupByID<RE::TESBoundObject>(Forms::Vanilla::XMarkerHeading);
		if (!player || !marker) return;
		if (player->IsInCombat()) {
			Notify("You can't mark a wedding venue during a fight.");
			return;
		}
		if (auto* pl = RE::ProcessLists::GetSingleton()) {
			for (auto& h : pl->highActorHandles) {
				auto a = h.get();
				if (!a || a->IsDead() || a.get() == player) continue;
				if (a->IsHostileToActor(player) && Dist(a.get(), player) < 4000.0f) {
					Notify("This place isn't safe for a wedding: there are hostiles nearby.");
					return;
				}
			}
		}
		if (player->GetParentCell() == Forms::Get().templeCell) {
			Notify("The Temple of Mara is always available as a venue.");
			return;
		}

		std::string name;
		if (auto* loc = player->GetCurrentLocation(); loc && loc->GetFullName() && *loc->GetFullName()) name = loc->GetFullName();
		else if (auto* cell = player->GetParentCell(); cell && cell->GetFullName() && *cell->GetFullName()) name = cell->GetFullName();
		else name = "Wedding venue";
		{
			int same = 0;
			for (auto& v : venues_) {
				if (v.name.starts_with(name)) ++same;
			}
			if (same) name += fmt::format(" ({})", same + 1);
		}

		// layout, facing where the player looks: the altar ahead, the couple before it, guests behind;
		// snap every marker to ground/floor with wall-clearance raycasts so nobody clips on slopes or walls.
		auto* cell = player->GetParentCell();
		const float a = player->GetAngleZ();
		const RE::NiPoint3 fwd{ std::sin(a), std::cos(a), 0.0f };
		const RE::NiPoint3 right{ std::cos(a), -std::sin(a), 0.0f };
		const RE::NiPoint3 base = player->GetPosition();
		RE::NiPoint3 center = SnapToGround(cell, base, base + fwd * 200.0f);
		if (std::abs(center.z - base.z) > 120.0f) {
			logger::info("MarkVenue rejected: center marker Z delta {:.1f} exceeds 120 units (baseZ={:.1f}, centerZ={:.1f})",
				center.z - base.z, base.z, center.z);
			Notify("This ground is too steep or uneven for a wedding venue.");
			return;
		}
		struct Spot { RE::NiPoint3 pos; float angle; bool fromBase; };
		const Spot spots[6] = {
			{ center, a, false },                                             // center (altar)
			{ center + fwd * 60.0f, a + RE::NI_PI, false },                   // officiant, facing the couple
			{ center - fwd * 70.0f + right * 55.0f, a, false },               // fiancé
			{ center - fwd * 320.0f - right * 140.0f, a, false },             // guests, player's side
			{ center - fwd * 320.0f + right * 140.0f, a, false },             // guests, fiancé's side
			{ center - fwd * 70.0f - right * 55.0f, a, true },                // player
		};
		RE::NiPoint3 resolved[6]{};
		resolved[0] = center;
		for (std::size_t i = 1; i < 6; ++i) {
			const RE::NiPoint3 pos = SnapToGround(cell, spots[i].fromBase ? base : center, spots[i].pos);
			if (std::abs(pos.z - base.z) > 120.0f) {
				logger::info("MarkVenue rejected: marker {} Z delta {:.1f} exceeds 120 units (baseZ={:.1f}, posZ={:.1f})",
					i, pos.z - base.z, base.z, pos.z);
				Notify("This ground is too steep or uneven for a wedding venue.");
				return;
			}
			resolved[i] = pos;
		}
		Venue v;
		v.name = name;
		std::vector<RE::NiPointer<RE::TESObjectREFR>> placed;
		for (std::size_t i = 0; i < 6; ++i) {
			auto ref = player->PlaceObjectAtMe(marker, true);
			if (!ref) {
				for (auto& p : placed) {
					p->Disable();
					p->SetDelete(true);
				}
				Notify("Couldn't mark the venue here.");
				return;
			}
			ref->data.angle = RE::NiPoint3{ 0.0f, 0.0f, spots[i].angle };
			ref->SetPosition(resolved[i]);
			v.markers[i] = ref->GetFormID();
			placed.push_back(std::move(ref));
		}
		std::array<RE::TESObjectREFR*, 6> m{};
		for (std::size_t i = 0; i < 6; ++i) m[i] = placed[i].get();
		PlanVenueSeating(m, v.realSeatCount, v.floorSeats);
		venues_.push_back(v);
		plannedVenue_ = static_cast<int>(venues_.size());
		RefreshStatus();
		ShowVenuePreview(plannedVenue_, false);
		logger::info("Venue marked: '{}' ({} venue(s), realSeats={}, floorSeats={}, baseZ={:.1f}, centerZ={:.1f})",
			v.name, venues_.size(), v.realSeatCount, v.floorSeats.size(), base.z, center.z);
		Notify(fmt::format("Wedding venue marked: {} ({} chair{}, {} floor seat{} arranged). Glowing orbs preview the officiant and seats for 20s.",
			v.name, v.realSeatCount, v.realSeatCount == 1 ? "" : "s",
			v.floorSeats.size(), v.floorSeats.size() == 1 ? "" : "s"));
	}

	void Courtship::PlanVenueSeating(const std::array<RE::TESObjectREFR*, 6>& a_m, std::uint32_t& a_outRealSeats, std::vector<SeatSpot>& a_outFloorSeats) const
	{
		a_outRealSeats = 0;
		a_outFloorSeats.clear();
		auto* cell = a_m[0] ? a_m[0]->GetParentCell() : nullptr;
		if (!cell || !cell->IsAttached()) return;

		if (auto seats = Guests::CountReachableFreeSeats(a_m[3], a_m[4], kGuestSitRadius, {}, true)) {
			a_outRealSeats = static_cast<std::uint32_t>(*seats);
		}
		constexpr std::size_t kTargetVenueSeats = 20;
		const std::size_t floorNeeded = a_outRealSeats < kTargetVenueSeats ? (kTargetVenueSeats - a_outRealSeats) : 0;
		if (floorNeeded == 0) return;

		const RE::NiPoint3 center = a_m[0]->GetPosition();
		const RE::NiPoint3 sideA = a_m[3]->GetPosition();
		const RE::NiPoint3 sideB = a_m[4]->GetPosition();
		const RE::NiPoint3 mid = (sideA + sideB) * 0.5f;
		RE::NiPoint3 back{ mid.x - center.x, mid.y - center.y, 0.0f };
		const float backLen = std::hypot(back.x, back.y);
		if (backLen > 10.0f) {
			back.x /= backLen;
			back.y /= backLen;
		} else {
			const float a = a_m[0]->GetAngleZ();
			back = { -std::sin(a), -std::cos(a), 0.0f };
		}
		const RE::NiPoint3 right{ back.y, -back.x, 0.0f };

		std::vector<RE::NiPoint3> seats;
		for (auto& s : Guests::FindSeatsNear(a_m[0], kSeatRadius)) seats.push_back(s.pos);
		const RE::NiPoint3 keepClear[4] = {
			center,
			a_m[1]->GetPosition(),
			a_m[2]->GetPosition(),
			a_m[5]->GetPosition()
		};
		auto dist2D = [](const RE::NiPoint3& p, const RE::NiPoint3& q) {
			return std::hypot(p.x - q.x, p.y - q.y);
		};
		auto trySpot = [&](const RE::NiPoint3& origin, const RE::NiPoint3& desired) {
			if (a_outFloorSeats.size() >= floorNeeded) return;
			const RE::NiPoint3 pos = SnapToGround(cell, origin, desired);
			if (std::abs(pos.z - origin.z) > kMaxGroundHeightDelta) return;
			if (dist2D(pos, origin) > 620.0f) return;
			for (auto& kc : keepClear) {
				if (dist2D(pos, kc) < 130.0f) return;
			}
			for (auto& sp : seats) {
				if (dist2D(pos, sp) < 80.0f) return;
			}
			for (auto& pp : a_outFloorSeats) {
				if (dist2D(pos, pp.pos) < 85.0f) return;
			}
			const float facing = std::atan2(center.x - pos.x, center.y - pos.y);
			a_outFloorSeats.push_back({ pos, facing });
		};

		constexpr float kStep = 95.0f;
		constexpr float kRowOffsets[] = { 0.0f, 1.0f, -1.0f, 2.0f, -2.0f, 3.0f, -3.0f };
		constexpr float kColOffsets[] = { 0.0f, 1.0f, -1.0f, 2.0f, -2.0f, 3.0f, -3.0f };
		for (float rOff : kRowOffsets) {
			for (float cOff : kColOffsets) {
				if (a_outFloorSeats.size() >= floorNeeded) break;
				const float stagger = (static_cast<int>(rOff) & 1) ? 0.5f * kStep : 0.0f;
				const RE::NiPoint3 delta = back * (rOff * kStep) + right * (cOff * kStep + stagger);
				trySpot(sideA, sideA + delta);
				if (a_outFloorSeats.size() >= floorNeeded) break;
				trySpot(sideB, sideB + back * (rOff * kStep) - right * (cOff * kStep + stagger));
			}
			if (a_outFloorSeats.size() >= floorNeeded) break;
		}
	}

	namespace
	{
		bool IsPreviewOrbBase(RE::FormID a_baseID)
		{
			return a_baseID == Forms::Vanilla::PreviewOfficiantOrb ||
			       a_baseID == Forms::Vanilla::PreviewCoupleOrb ||
			       a_baseID == Forms::Vanilla::PreviewSeatOrb;
		}

		MarkerDeleteResult TryDeletePreviewOrb(RE::FormID a_id)
		{
			auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(a_id);
			if (!r) return MarkerDeleteResult::kNotFound;
			auto* base = r->GetBaseObject();
			if (!base || !IsPreviewOrbBase(base->GetFormID())) {
				logger::warn("Preview orb {:08X} refers to unexpected base {:08X}; dropping ID without deleting",
					a_id, base ? base->GetFormID() : 0);
				return MarkerDeleteResult::kWrongBase;
			}
			r->Disable();
			r->SetDelete(true);
			return MarkerDeleteResult::kDeleted;
		}
	}

	void Courtship::ClearPreviewOrbs()
	{
		for (auto id : previewOrbs_) {
			const auto res = TryDeletePreviewOrb(id);
			if (res == MarkerDeleteResult::kNotFound &&
				std::ranges::find(pendingCleanupOrbs_, id) == pendingCleanupOrbs_.end()) {
				pendingCleanupOrbs_.push_back(id);
				logger::warn("Preview orb {:08X} not found during cleanup; will retry later", id);
			}
		}
		previewOrbs_.clear();
		previewTimer_ = 0.0f;
		previewVenue_ = -1;
		previewCell_ = 0;
		previewIsInterior_ = false;
		previewWorld_ = 0;
		previewCenter_ = {};
	}

	void Courtship::RetryPendingOrbCleanup()
	{
		if (pendingCleanupOrbs_.empty()) return;
		std::vector<RE::FormID> remaining;
		std::size_t deleted = 0;
		std::size_t dropped = 0;
		for (auto id : pendingCleanupOrbs_) {
			const auto res = TryDeletePreviewOrb(id);
			if (res == MarkerDeleteResult::kDeleted) {
				++deleted;
			} else if (res == MarkerDeleteResult::kWrongBase) {
				++dropped;
			} else {
				remaining.push_back(id);
			}
		}
		pendingCleanupOrbs_ = std::move(remaining);
		if (deleted > 0 || dropped > 0) {
			logger::info("Cleaned up {} deferred preview orb(s), dropped {} invalid ID(s) ({} still pending)",
				deleted, dropped, pendingCleanupOrbs_.size());
		}
	}

	void Courtship::PreviewVenue(int a_index)
	{
		std::scoped_lock l(lock_);
		ShowVenuePreview(a_index, true);
	}

	void Courtship::ShowVenuePreview(int a_index, bool a_allowToggleOff)
	{
		if (a_allowToggleOff && !previewOrbs_.empty() && previewVenue_ == a_index) {
			ClearPreviewOrbs();
			Notify("Venue preview markers hidden.");
			return;
		}
		ClearPreviewOrbs();

		auto* player = RE::PlayerCharacter::GetSingleton();
		std::array<RE::TESObjectREFR*, 6> m{};
		if (!player || !ResolveVenue(a_index, m)) {
			Notify("That venue could not be found.");
			return;
		}
		auto* cell = m[0]->GetParentCell();
		const bool isInterior = cell && cell->IsInteriorCell();
		const bool playerHere = cell && cell->IsAttached() &&
			(isInterior ? (player->GetParentCell() == cell) : (Dist(player, m[0]) < kStartDistance));
		if (!playerHere) {
			Notify("Go to that venue to preview its officiant and seat markers.");
			return;
		}

		// Backfill pre-arranged seating for older saved venues if needed.
		if (a_index > 0 && static_cast<std::size_t>(a_index - 1) < venues_.size()) {
			auto& v = venues_[static_cast<std::size_t>(a_index - 1)];
			if (v.floorSeats.empty() && v.realSeatCount == 0) {
				PlanVenueSeating(m, v.realSeatCount, v.floorSeats);
			}
		}

		auto& f = Forms::Get();
		auto spawnOrb = [&](RE::TESBoundObject* a_obj, const RE::NiPoint3& a_pos) {
			if (!a_obj) return;
			if (auto ref = m[0]->PlaceObjectAtMe(a_obj, false)) {
				ref->SetPosition(a_pos);
				previewOrbs_.push_back(ref->GetFormID());
			}
		};

		// Bright Magelight orb where Maramal / the officiant will stand; bright orbs for couple; medium orbs for seats.
		auto* offOrb = f.previewOfficiantOrb ? f.previewOfficiantOrb : f.previewCoupleOrb;
		auto* coupleOrb = f.previewCoupleOrb ? f.previewCoupleOrb : offOrb;
		auto* seatOrb = f.previewSeatOrb ? f.previewSeatOrb : coupleOrb;

		spawnOrb(offOrb, m[1]->GetPosition() + RE::NiPoint3{ 0.0f, 0.0f, 95.0f });
		spawnOrb(coupleOrb, m[2]->GetPosition() + RE::NiPoint3{ 0.0f, 0.0f, 60.0f });
		spawnOrb(coupleOrb, m[5]->GetPosition() + RE::NiPoint3{ 0.0f, 0.0f, 60.0f });

		std::size_t realOrbs = 0;
		if (auto seats = Guests::FindReachableFreeSeats(m[3], m[4], kGuestSitRadius, {}, true)) {
			for (const auto& s : *seats) {
				spawnOrb(seatOrb, s.pos + RE::NiPoint3{ 0.0f, 0.0f, 35.0f });
				++realOrbs;
			}
		}
		std::size_t floorOrbs = 0;
		if (a_index > 0 && static_cast<std::size_t>(a_index - 1) < venues_.size()) {
			for (const auto& fs : venues_[static_cast<std::size_t>(a_index - 1)].floorSeats) {
				spawnOrb(seatOrb, fs.pos + RE::NiPoint3{ 0.0f, 0.0f, 35.0f });
				++floorOrbs;
			}
		}

		previewTimer_ = 20.0f;
		previewVenue_ = a_index;
		previewCell_ = cell->GetFormID();
		previewIsInterior_ = isInterior;
		previewWorld_ = (!isInterior && m[0]->GetWorldspace()) ? m[0]->GetWorldspace()->GetFormID() : 0;
		previewCenter_ = m[0]->GetPosition();
		logger::info("Venue preview shown for index {}: {} orb(s) (officiant + couple + {} chair(s) + {} floor seat(s))",
			a_index, previewOrbs_.size(), realOrbs, floorOrbs);
		if (a_allowToggleOff) {
			Notify(fmt::format("Showing venue preview for 20s ({} chair{}, {} floor seat{}).",
				realOrbs, realOrbs == 1 ? "" : "s", floorOrbs, floorOrbs == 1 ? "" : "s"));
		}
	}

	// ------------------------------------------------------------------ vanilla reset

	void Courtship::ResetVanillaMarriage()
	{
		bool hadPermission = false;
		{
			std::scoped_lock l(lock_);
			hadPermission = permission_;
			permission_ = false;
			SyncGlobals();
		}
		if (hadPermission) {
			Notify("Your previous Temple of Mara wedding permission was reset (donation not refunded).");
		}
		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* fin = FinSpouse(f.fin);
		const std::string who = fin ? fin->GetDisplayFullName() : "";
		if (fin) {
			SetRank(fin, f.vanillaSpouseFaction, -1);
			if (f.playerMarried) Papyrus::CallMethod(fin, "Actor", "RemoveFromFaction", f.playerMarried);
		}
		StopAndReset(f.fin);
		StopAndReset(f.wedding);
		StopAndReset(f.breakUp);
		StopAndReset(f.marriage);
		if (player && f.playerMarried) Papyrus::CallMethod(player, "Actor", "RemoveFromFaction", f.playerMarried);
		Later(1000ms, []() { StartQuest(Forms::Get().marriage); });
		Later(3000ms, [who]() {
			auto* q = Forms::Get().marriage;
			if (q && Running(q) && q->GetCurrentStageID() < 10) Papyrus::CallMethod(q, "Quest", "SetStage", 10);
			logger::info("Vanilla marriage reset: courtship quest running={} stage={}", q && Running(q), q ? q->GetCurrentStageID() : 0);
			if (q && !Running(q)) {
				// diagnostics: a quest that can't fill a required alias refuses to start
				auto* m = Forms::Maramal();
				logger::info("  courtship quest did not start. Maramal: {} (dead={}, disabled={}, cell={})", m ? "found" : "MISSING",
					m && m->IsDead(), m && m->IsDisabled(), m && m->GetParentCell() ? m->GetParentCell()->GetFormEditorID() : "?");
				DumpQuest(q, "RelationshipMarriage after start attempt");
			}
			if (q && !Running(q)) {
				Notify("The vanilla courtship quest won't start in this save. This mod handles your marriages instead (the first one is free).");
				return;
			}
			Notify(who.empty() ? std::string("The vanilla marriage is reset: your next marriage is the normal vanilla one.")
			                   : fmt::format("The vanilla marriage is reset. {} stays married to you through this mod; your next marriage is the normal vanilla one.", who));
		});
	}

	// ------------------------------------------------------------------ serialization
	// v1/v2 (1.x): fiance, scheduled, day, [guests];  v3 (2.0): see Save.

	void Courtship::Save(SKSE::SerializationInterface* a_intfc) const
	{
		std::scoped_lock l(lock_);
		a_intfc->WriteRecordData(fiance_);
		const auto saveStage = stage_ == Stage::kReception ? Stage::kNone : stage_;
		a_intfc->WriteRecordData(static_cast<std::int32_t>(saveStage));
		a_intfc->WriteRecordData(ceremonyDay_);
		a_intfc->WriteRecordData(static_cast<std::uint8_t>(permission_));
		a_intfc->WriteRecordData(static_cast<std::int32_t>(plannedVenue_));
		a_intfc->WriteRecordData(officiant_);
		a_intfc->WriteRecordData(static_cast<std::int32_t>(venue_));
		a_intfc->WriteRecordData(static_cast<std::uint32_t>(venues_.size()));
		for (auto& v : venues_) {
			WriteString(a_intfc, v.name);
			for (auto id : v.markers) a_intfc->WriteRecordData(id);
			a_intfc->WriteRecordData(v.realSeatCount);
			a_intfc->WriteRecordData(static_cast<std::uint32_t>(v.floorSeats.size()));
			for (const auto& fs : v.floorSeats) {
				a_intfc->WriteRecordData(fs.pos.x);
				a_intfc->WriteRecordData(fs.pos.y);
				a_intfc->WriteRecordData(fs.pos.z);
				a_intfc->WriteRecordData(fs.heading);
			}
		}
		a_intfc->WriteRecordData(static_cast<std::uint32_t>(guests_.size()));
		for (std::size_t i = 0; i < guests_.size(); ++i) {
			a_intfc->WriteRecordData(guests_[i]);
			WriteString(a_intfc, i < guestNames_.size() ? guestNames_[i].first : std::string());
			WriteString(a_intfc, i < guestNames_.size() ? guestNames_[i].second : std::string());
		}
		const auto totalMarkers = groundMarkers_.size() + deferredMarkers_.size() + pendingCleanupMarkers_.size();
		a_intfc->WriteRecordData(static_cast<std::uint32_t>(totalMarkers));
		for (auto id : groundMarkers_) a_intfc->WriteRecordData(id);
		for (auto id : deferredMarkers_) a_intfc->WriteRecordData(id);
		for (auto id : pendingCleanupMarkers_) a_intfc->WriteRecordData(id);
		const auto totalOrbs = previewOrbs_.size() + pendingCleanupOrbs_.size();
		a_intfc->WriteRecordData(static_cast<std::uint32_t>(totalOrbs));
		for (auto id : previewOrbs_) a_intfc->WriteRecordData(id);
		for (auto id : pendingCleanupOrbs_) a_intfc->WriteRecordData(id);
		const auto totalPrayer = disabledPrayerMarkers_.size() + pendingRestorePrayerMarkers_.size();
		a_intfc->WriteRecordData(static_cast<std::uint32_t>(totalPrayer));
		for (auto id : disabledPrayerMarkers_) a_intfc->WriteRecordData(id);
		for (auto id : pendingRestorePrayerMarkers_) a_intfc->WriteRecordData(id);
		a_intfc->WriteRecordData(arrangementGold_);
		a_intfc->WriteRecordData(vanillaArrangementGold_);
	}

	void Courtship::Load(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version)
	{
		std::scoped_lock l(lock_);
		Revert();
		auto resolve = [&](RE::FormID a_old) -> RE::FormID {
			RE::FormID id = 0;
			return a_old && a_intfc->ResolveFormID(a_old, id) ? id : 0;
		};
		RE::FormID old = 0;
		if (a_version == 1 || a_version == 2) {
			std::uint8_t sched = 0;
			a_intfc->ReadRecordData(old);
			a_intfc->ReadRecordData(sched);
			a_intfc->ReadRecordData(ceremonyDay_);
			fiance_ = resolve(old);
			stage_ = fiance_ ? Stage::kEngaged : Stage::kNone;   // 1.x weddings are arranged again with the planner
			return;
		}
		if (a_version != 3 && a_version != 4 && a_version != 5 && a_version != 6 && a_version != 7 && a_version != 8) return;
		std::int32_t st = 0, planned = 0, venue = 0;
		std::uint8_t perm = 0;
		a_intfc->ReadRecordData(old);
		a_intfc->ReadRecordData(st);
		a_intfc->ReadRecordData(ceremonyDay_);
		a_intfc->ReadRecordData(perm);
		a_intfc->ReadRecordData(planned);
		RE::FormID off = 0;
		a_intfc->ReadRecordData(off);
		a_intfc->ReadRecordData(venue);
		fiance_ = resolve(old);
		stage_ = fiance_ ? static_cast<Stage>(std::clamp(st, 0, 4)) : Stage::kNone;
		permission_ = perm != 0;
		officiant_ = resolve(off);
		std::uint32_t n = 0;
		a_intfc->ReadRecordData(n);
		for (std::uint32_t i = 0; i < n && i < 256; ++i) {
			Venue v;
			v.name = ReadString(a_intfc);
			bool ok = true;
			for (auto& id : v.markers) {
				RE::FormID raw = 0;
				a_intfc->ReadRecordData(raw);
				id = resolve(raw);
				ok = ok && id != 0;
			}
			if (a_version >= 5) {
				a_intfc->ReadRecordData(v.realSeatCount);
				std::uint32_t fn = 0;
				a_intfc->ReadRecordData(fn);
				for (std::uint32_t fi = 0; fi < fn && fi < 64; ++fi) {
					SeatSpot fs{};
					a_intfc->ReadRecordData(fs.pos.x);
					a_intfc->ReadRecordData(fs.pos.y);
					a_intfc->ReadRecordData(fs.pos.z);
					a_intfc->ReadRecordData(fs.heading);
					v.floorSeats.push_back(fs);
				}
			}
			if (ok) venues_.push_back(std::move(v));
		}
		plannedVenue_ = std::clamp(planned, 0, static_cast<int>(venues_.size()));
		venue_ = std::clamp(venue, 0, static_cast<int>(venues_.size()));
		a_intfc->ReadRecordData(n);
		for (std::uint32_t i = 0; i < n && i < 4096; ++i) {
			RE::FormID g = 0;
			a_intfc->ReadRecordData(g);
			auto name = ReadString(a_intfc);
			auto why = ReadString(a_intfc);
			if (const auto id = resolve(g)) {
				guests_.push_back(id);
				guestNames_.emplace_back(std::move(name), std::move(why));
			}
		}
		if (a_version >= 4) {
			a_intfc->ReadRecordData(n);
			for (std::uint32_t i = 0; i < n && i < 256; ++i) {
				RE::FormID raw = 0;
				a_intfc->ReadRecordData(raw);
				if (const auto id = resolve(raw)) groundMarkers_.push_back(id);
			}
		}
		if (a_version >= 6) {
			a_intfc->ReadRecordData(n);
			for (std::uint32_t i = 0; i < n && i < 256; ++i) {
				RE::FormID raw = 0;
				a_intfc->ReadRecordData(raw);
				if (const auto id = resolve(raw)) previewOrbs_.push_back(id);
			}
		}
		if (a_version >= 7) {
			a_intfc->ReadRecordData(n);
			for (std::uint32_t i = 0; i < n && i < 256; ++i) {
				RE::FormID raw = 0;
				a_intfc->ReadRecordData(raw);
				if (const auto id = resolve(raw)) disabledPrayerMarkers_.push_back(id);
			}
		}
		if (a_version >= 8) {
			a_intfc->ReadRecordData(arrangementGold_);
			a_intfc->ReadRecordData(vanillaArrangementGold_);
		}
	}

	void Courtship::Revert()
	{
		std::scoped_lock l(lock_);
		fiance_ = 0;
		receptionSpouse_ = 0;
		stage_ = Stage::kNone;
		ceremonyDay_ = 0.0f;
		permission_ = false;
		venues_.clear();
		plannedVenue_ = 0;
		officiant_ = 0;
		venue_ = 0;
		arrangementGold_ = -1;
		vanillaArrangementGold_ = -1;
		debtHoldNotified_ = false;
		guests_.clear();
		guestSlots_.clear();
		guestNames_.clear();
		followerSteered_.clear();
		followerSlots_.clear();
		guestSteered_.clear();
		groundMarkers_.clear();
		deferredMarkers_.clear();
		pendingCleanupMarkers_.clear();
		disabledPrayerMarkers_.clear();
		pendingRestorePrayerMarkers_.clear();
		guestLastPos_.clear();
		guestStuckTicks_.clear();
		helpSitterState_.clear();
		sitterClock_ = 0.0f;
		ceremonySpouse_ = 0;
		groundMarkersTargetSitters_ = 0;
		waited_ = 0.0f;
		altarWait_ = 0.0f;
		arrived_ = 0;
		ceremonyTime_ = 0.0f;
		receptionTime_ = 0.0f;
		readyNotified_ = false;
		settleNotified_ = false;
		gatheringCloseTriggered_ = false;
		missingPrincipalNotified_ = false;
		arrangedBlockLogged_ = false;
		closingSpeechDone_ = false;
		receptionCelebrated_ = false;
		groundMarkersPlaced_ = false;
		venueRealSeats_ = 0;
		deferredPlace_.clear();
		strippedHomeSpouses_.clear();
		previewOrbs_.clear();
		pendingCleanupOrbs_.clear();
		previewTimer_ = 0.0f;
		previewVenue_ = -1;
		previewCell_ = 0;
		previewIsInterior_ = false;
		previewWorld_ = 0;
		previewCenter_ = {};
		officiantLastPos_ = {};
		officiantStuckTicks_ = 0;
		cachedStatus_ = {};
		g_lastVanillaSpouse = 0;
	}
}
