#include "Guests.h"
#include "Config.h"
#include "Forms.h"
#include "Native.h"
#include "Papyrus.h"
#include "Spouses.h"

namespace MM::Guests
{
	using namespace Util;
	namespace V = Forms::Vanilla;

	namespace
	{
		constexpr std::int32_t kGuestPriority = 110;   // same as the ceremony packages, above SFF (100/101)

		struct Hold
		{
			const char* name;       // as in the FavorJarlsMakeFriends quest properties
			RE::FormID  crimeFaction;
		};
		constexpr Hold kHolds[] = {
			{ "Eastmarch", 0x000267E3 }, { "Falkreath", 0x00028170 }, { "Haafingar", 0x00029DB0 },
			{ "Hjaalmarch", 0x0002816D }, { "Pale", 0x0002816E }, { "Reach", 0x0002816C },
			{ "Rift", 0x0002816B }, { "Whiterun", 0x000267EA }, { "Winterhold", 0x0002816F },
		};

		// A group invites its members when you belong to it (faction) or stand well with it (quest done).
		struct Group
		{
			const char*      label;
			std::string_view plugin;           // master that defines the forms
			RE::FormID       playerFaction;    // you are a member (0 = none)
			RE::FormID       standingQuest;    // or: this quest is completed (0 = none)
			RE::FormID       members[2];       // who to invite
		};
		constexpr auto kSkyrim = "Skyrim.esm"sv;
		constexpr auto kDawnguard = "Dawnguard.esm"sv;
		constexpr auto kDragonborn = "Dragonborn.esm"sv;
		constexpr Group kGroups[] = {
			{ "Companions", kSkyrim, 0x048362, 0, { 0x048362, 0 } },
			{ "College of Winterhold", kSkyrim, 0x01F259, 0, { 0x01F259, 0 } },
			{ "Thieves Guild", kSkyrim, 0x029DA9, 0, { 0x029DA9, 0 } },
			{ "Dark Brotherhood", kSkyrim, 0x01BDB3, 0, { 0x01BDB3, 0 } },
			{ "Blades", kSkyrim, 0x072834, 0, { 0x072834, 0 } },
			{ "Imperial Legion", kSkyrim, 0x02BF9A, 0, { 0x01C9FC, 0 } },
			{ "Stormcloaks", kSkyrim, 0x02BF9B, 0, { 0x01C9FD, 0 } },
			// Dawnguard: DLC1DawnguardFaction (+ DLC1HunterFaction), Volkihar: DLC1VampireFaction
			{ "Dawnguard", kDawnguard, 0x014217, 0, { 0x014217, 0x003375 } },
			{ "Volkihar", kDawnguard, 0x003376, 0, { 0x003376, 0 } },
			// Dragonborn: no joinable factions; good standing = the group's key quest completed
			{ "Skaal", kDragonborn, 0, 0x017F90, { 0x018F9A, 0 } },            // The Fate of the Skaal (DLC2MQ03)
			{ "House Telvanni (Tel Mithryn)", kDragonborn, 0, 0x0195A1, { 0x017775, 0 } },   // Old Friends (DLC2TT2)
			{ "House Redoran (Raven Rock)", kDragonborn, 0, 0x018B14, { 0x018279, 0 } },     // Served Cold (DLC2RR02)
			{ "Thirsk Mead Hall", kDragonborn, 0, 0x01A50B, { 0x01A514, 0 } },  // Retaking Thirsk (DLC2MH01)
		};

		template <class T>
		T* FormIn(std::string_view a_plugin, RE::FormID a_local)
		{
			if (!a_local) return nullptr;
			if (a_plugin == kSkyrim) return RE::TESForm::LookupByID<T>(a_local);
			auto* dh = RE::TESDataHandler::GetSingleton();
			return dh && dh->LookupModByName(a_plugin) ? dh->LookupForm<T>(a_local, a_plugin) : nullptr;
		}

		template <class T>
		T* Form(RE::FormID a_id) { return RE::TESForm::LookupByID<T>(a_id); }

		// GetRelationshipRank(target) of a_actor, evaluated like a dialogue condition (covers relationships
		// set at runtime too). Returns 0..4, or 0 for none / negative.
		int RankWith(RE::Actor* a_actor, RE::Actor* a_target)
		{
			if (!a_actor || !a_target) return 0;
			for (int r = 4; r >= 1; --r) {
				RE::TESConditionItem cond;
				cond.data.functionData.function = RE::FUNCTION_DATA::FunctionID::kGetRelationshipRank;
				cond.data.functionData.params[0] = a_target;
				cond.data.comparisonValue.f = static_cast<float>(r);
				cond.data.flags.opCode = RE::CONDITION_ITEM_DATA::OpCode::kGreaterThanOrEqualTo;
				cond.data.object = RE::CONDITIONITEMOBJECT::kSelf;
				RE::ConditionCheckParams params(a_actor, nullptr);
				if (cond(params)) return r;
			}
			return 0;
		}

		// Same check the vanilla guards use: the "get out of jail" flags set when you become thane.
		bool IsThane(const char* a_hold)
		{
			auto* quest = Form<RE::TESQuest>(V::FavorJarlsMakeFriends);
			auto* vm = Papyrus::VM();
			auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
			if (!quest || !policy) return false;
			const auto handle = policy->GetHandleForObject(static_cast<RE::VMTypeID>(quest->GetFormType()), quest);
			RE::BSTSmartPointer<RE::BSScript::Object> obj;
			if (!vm->FindBoundObject(handle, "FavorJarlsMakeFriendsScript", obj) || !obj) return false;
			for (const char* gov : { "Imp", "Sons" }) {
				const auto name = fmt::format("{}{}GetOutofJail", a_hold, gov);
				const auto* v = obj->GetProperty(RE::BSFixedString(name.c_str()));
				if (!v) continue;
				if ((v->IsInt() && v->GetSInt() > 0) || (v->IsBool() && v->GetBool())) return true;
			}
			return false;
		}

		struct Pool
		{
			RE::Actor*                               lover{ nullptr };
			std::vector<RE::Actor*>                  all;       // eligible actors
			std::unordered_map<RE::TESNPC*, RE::Actor*> byBase;
		};

		Pool Scan(RE::Actor* a_lover)
		{
			Pool p;
			p.lover = a_lover;
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* maramal = Forms::Maramal();
			auto [map, lock] = RE::TESForm::GetAllForms();
			RE::BSReadLockGuard guard{ lock.get() };
			if (!map) return p;
			for (auto& [id, form] : *map) {
				auto* a = form ? form->As<RE::Actor>() : nullptr;
				if (!a || a->IsPlayerRef() || a == a_lover || a == maramal) continue;
				if (a->IsDead() || a->IsDisabled() || a->IsChild() || a->IsInCombat()) continue;
				auto* base = a->GetActorBase();
				if (!base || !base->IsUnique()) continue;
				if (player && a->IsHostileToActor(player)) continue;
				p.all.push_back(a);
				p.byBase.emplace(base, a);
			}
			return p;
		}
	}

	std::vector<Guest> Pick(RE::Actor* a_lover)
	{
		const auto& c = Config();
		auto* player = RE::PlayerCharacter::GetSingleton();
		std::vector<Guest> out;
		if (!a_lover || !player) return out;
		auto pool = Scan(a_lover);
		std::unordered_set<RE::FormID> taken;

		auto add = [&](RE::Actor* a, std::string why, bool loverSide) {
			if (!a || !taken.insert(a->GetFormID()).second) return;
			out.push_back({ a->GetFormID(), a->GetDisplayFullName(), std::move(why), loverSide });
		};
		auto eligible = [&](RE::Actor* a) { return a && std::ranges::find(pool.all, a) != pool.all.end(); };

		auto friendsOf = [&](RE::Actor* target, RE::Actor* other) {
			std::vector<std::pair<int, RE::Actor*>> list;
			for (auto* a : pool.all) {
				if (a == other) continue;
				if (const int r = RankWith(a, target); r >= 1) list.emplace_back(r, a);
			}
			std::ranges::stable_sort(list, [](auto& x, auto& y) { return x.first > y.first; });
			return list;
		};

		if (c.guests) {
			for (auto id : { V::DinyaRef, V::BriehlRef }) {
				if (auto* a = Form<RE::Actor>(id); a && !a->IsDead() && !a->IsDisabled()) add(a, "Temple of Mara", false);
			}
			int n = 0;
			for (auto& [r, a] : friendsOf(player, a_lover)) {
				if (n >= c.guestFriendsPerSide) break;
				if (!taken.contains(a->GetFormID())) {
					add(a, "your friend", false);
					++n;
				}
			}
			n = 0;
			for (auto& [r, a] : friendsOf(a_lover, player)) {
				if (n >= c.guestFriendsPerSide) break;
				if (!taken.contains(a->GetFormID())) {
					add(a, fmt::format("{}'s friend", a_lover->GetDisplayFullName()), true);
					++n;
				}
			}
		}
		if (c.guestSpouses) {
			for (auto& s : Spouses::Get().Snapshot()) {
				if (auto* a = s.Actor(); eligible(a)) add(a, "your spouse", false);
			}
		}
		if (c.guestFollowers) {
			auto* follower = Form<RE::TESFaction>(V::CurrentFollowerFaction);
			auto* housecarl = Form<RE::TESFaction>(V::PlayerHousecarlFaction);
			auto* sff = Forms::Get().sffManaged;
			for (auto* a : pool.all) {
				if (FactionRank(a, follower) >= 0 || FactionRank(a, sff) >= 0) add(a, "your follower", false);
				else if (FactionRank(a, housecarl) >= 0) add(a, "your housecarl", false);
			}
		}
		if (c.guestFamily) {
			auto* loverBase = a_lover->GetActorBase();
			auto [map, lock] = RE::TESForm::GetAllForms();
			std::vector<RE::TESNPC*> relatives;
			{
				RE::BSReadLockGuard guard{ lock.get() };
				if (map) {
					for (auto& [id, form] : *map) {
						auto* rel = form && form->GetFormType() == RE::FormType::Relationship ? static_cast<RE::BGSRelationship*>(form) : nullptr;
						if (!rel || !rel->assocType || !rel->assocType->flags.all(RE::BGSAssociationType::FLAGS::kFamily)) continue;
						if (rel->npc1 == loverBase && rel->npc2) relatives.push_back(rel->npc2);
						else if (rel->npc2 == loverBase && rel->npc1) relatives.push_back(rel->npc1);
					}
				}
			}
			for (auto* npc : relatives) {
				if (auto it = pool.byBase.find(npc); it != pool.byBase.end()) add(it->second, fmt::format("{}'s family", a_lover->GetDisplayFullName()), true);
			}
		}
		if (c.guestFactions) {
			for (auto& g : kGroups) {
				auto* mine = FormIn<RE::TESFaction>(g.plugin, g.playerFaction);
				auto* quest = FormIn<RE::TESQuest>(g.plugin, g.standingQuest);
				const bool member = mine && FactionRank(player, mine) >= 0;
				const bool standing = quest && quest->IsCompleted();
				if (!member && !standing) continue;
				logger::info("Guest group {}: {}", g.label, member ? "member" : "good standing");
				std::vector<std::pair<int, RE::Actor*>> list;
				for (auto* a : pool.all) {
					int best = -1;
					for (auto id : g.members) {
						if (auto* f = FormIn<RE::TESFaction>(g.plugin, id)) best = std::max(best, FactionRank(a, f));
					}
					if (best >= 0) list.emplace_back(best, a);
				}
				std::ranges::stable_sort(list, [](auto& x, auto& y) { return x.first > y.first; });   // leaders first
				int n = 0;
				for (auto& [r, a] : list) {
					if (n >= c.guestFactionEach) break;
					if (!taken.contains(a->GetFormID())) {
						add(a, g.label, false);
						++n;
					}
				}
			}
		}
		if (c.guestJarls) {
			auto* jarl = Form<RE::TESFaction>(V::JobJarlFaction);
			auto* steward = Form<RE::TESFaction>(V::JobStewardFaction);
			for (auto& h : kHolds) {
				const bool thane = IsThane(h.name);
				logger::info("Thane of {}: {}", h.name, thane);
				if (!thane) continue;
				auto* crime = Form<RE::TESFaction>(h.crimeFaction);
				for (auto* a : pool.all) {
					if (FactionRank(a, crime) < 0) continue;
					if (FactionRank(a, jarl) >= 0) add(a, fmt::format("Jarl ({})", h.name), false);
					else if (FactionRank(a, steward) >= 0) add(a, fmt::format("Steward ({})", h.name), false);
				}
			}
		}
		logger::info("Wedding guests: {}", out.size());
		for (auto& g : out) logger::info("  {} [{:08X}] - {}", g.name, g.ref, g.why);
		return out;
	}

	namespace
	{
		constexpr RE::FormID kDinyaSeat = 0x00029CDC;   // furniture used by Dinya's and Briehl's own packages
		constexpr RE::FormID kBriehlSeat = 0x00029CD7;
		constexpr RE::FormID kDoNothing = 0x000654E2;   // DoNothing: keeps a seated guest where they are

		bool IsPriest(RE::FormID a_ref) { return a_ref == V::DinyaRef || a_ref == V::BriehlRef; }

		RE::NiPoint3 MarkerWorld(RE::TESObjectREFR* a_ref, const RE::BSFurnitureMarker& a_m)
		{
			const float a = a_ref->GetAngleZ();
			const float c = std::cos(a), s = std::sin(a);
			const auto p = a_ref->GetPosition();
			return { p.x + a_m.offset.x * c + a_m.offset.y * s, p.y - a_m.offset.x * s + a_m.offset.y * c, p.z + a_m.offset.z };
		}
	}

	std::vector<SeatSpot> FindSeats()
	{
		std::vector<SeatSpot> out;
		auto* cell = Forms::Get().templeCell;
		if (!cell) return out;
		cell->ForEachReference([&](RE::TESObjectREFR* r) {
			auto* base = r ? r->GetBaseObject() : nullptr;
			if (!base || base->GetFormType() != RE::FormType::Furniture || r->IsDisabled()) return RE::BSContainer::ForEachResult::kContinue;
			if (base->GetFormID() == V::SitCrossLeggedMarker || Forms::IsPrayerMarker(base->GetFormID())) return RE::BSContainer::ForEachResult::kContinue;
			if (r->GetFormID() == kDinyaSeat || r->GetFormID() == kBriehlSeat) return RE::BSContainer::ForEachResult::kContinue;
			auto* root = r->Get3D();
			auto* node = root ? root->GetExtraData<RE::BSFurnitureMarkerNode>("FRN") : nullptr;
			if (!node) return RE::BSContainer::ForEachResult::kContinue;
			for (auto& m : node->markers) {
				if (!m.animationType.any(RE::BSFurnitureMarker::AnimationType::kSit)) continue;
				out.push_back({ r->GetFormID(), MarkerWorld(r, m), r->GetAngleZ() + m.heading });
			}
			return RE::BSContainer::ForEachResult::kContinue;
		});
		logger::info("Temple seats found: {}", out.size());
		return out;
	}

	std::vector<SeatSpot> FindSeatsNear(RE::TESObjectREFR* a_center, float a_radius)
	{
		std::vector<SeatSpot> out;
		auto* cell = a_center ? a_center->GetParentCell() : nullptr;
		if (!cell || !cell->IsAttached()) return out;
		if (cell == Forms::Get().templeCell) return FindSeats();
		const auto c = a_center->GetPosition();
		cell->ForEachReference([&](RE::TESObjectREFR* r) {
			auto* base = r ? r->GetBaseObject() : nullptr;
			if (!base || base->GetFormType() != RE::FormType::Furniture || r->IsDisabled()) return RE::BSContainer::ForEachResult::kContinue;
			if (base->GetFormID() == V::SitCrossLeggedMarker || Forms::IsPrayerMarker(base->GetFormID())) return RE::BSContainer::ForEachResult::kContinue;
			if (r->GetPosition().GetDistance(c) > a_radius) return RE::BSContainer::ForEachResult::kContinue;
			auto* root = r->Get3D();
			auto* node = root ? root->GetExtraData<RE::BSFurnitureMarkerNode>("FRN") : nullptr;
			if (!node) return RE::BSContainer::ForEachResult::kContinue;
			for (auto& m : node->markers) {
				if (!m.animationType.any(RE::BSFurnitureMarker::AnimationType::kSit)) continue;
				out.push_back({ r->GetFormID(), MarkerWorld(r, m), r->GetAngleZ() + m.heading });
			}
			return RE::BSContainer::ForEachResult::kContinue;
		});
		return out;
	}

	std::optional<std::size_t> CountSeatsNear(RE::TESObjectREFR* a_center, float a_radius)
	{
		auto* cell = a_center ? a_center->GetParentCell() : nullptr;
		if (!cell || !cell->IsAttached()) return std::nullopt;
		const auto n = FindSeatsNear(a_center, a_radius).size();
		logger::info("Seats near the venue: {}", n);
		return n;
	}

	std::optional<std::vector<SeatSpot>> FindReachableFreeSeats(RE::TESObjectREFR* a_sideA, RE::TESObjectREFR* a_sideB, float a_radius,
		const std::vector<RE::FormID>& a_guests, bool a_ignoreOccupied)
	{
		auto* cell = a_sideA ? a_sideA->GetParentCell() : nullptr;
		if (!cell || !cell->IsAttached() || !a_sideB) return std::nullopt;
		const auto posA = a_sideA->GetPosition();
		const auto posB = a_sideB->GetPosition();
		const bool isTemple = cell == Forms::Get().templeCell;

		std::unordered_set<RE::FormID> guestSet(a_guests.begin(), a_guests.end());
		std::vector<RE::NiPoint3> seatedOthers;
		if (!a_ignoreOccupied) {
			cell->ForEachReference([&](RE::TESObjectREFR* r) {
				auto* a = r ? r->As<RE::Actor>() : nullptr;
				if (!a || a->IsDead() || guestSet.contains(a->GetFormID())) return RE::BSContainer::ForEachResult::kContinue;
				auto* st = a->AsActorState();
				if (!st || st->GetSitSleepState() != RE::SIT_SLEEP_STATE::kIsSitting) return RE::BSContainer::ForEachResult::kContinue;
				const auto p = a->GetPosition();
				if (std::min(p.GetDistance(posA), p.GetDistance(posB)) <= a_radius + 100.0f) {
					seatedOthers.push_back(p);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}

		auto* world = !isTemple ? cell->GetbhkWorld() : nullptr;
		const float worldScale = world ? RE::bhkWorld::GetWorldScale() : 0.0f;
		const auto losFilter = static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);

		auto hasLineOfSight = [&](const RE::NiPoint3& a_from, const RE::NiPoint3& a_to) -> bool {
			if (!world) return true;
			const RE::NiPoint3 from{ a_from.x, a_from.y, a_from.z + 55.0f };
			const RE::NiPoint3 fullTo{ a_to.x, a_to.y, a_to.z + 55.0f };
			const RE::NiPoint3 delta = fullTo - from;
			const float len = delta.Length();
			if (len <= 45.0f) return true;
			const RE::NiPoint3 to = from + delta * ((len - 35.0f) / len);
			RE::BSReadLockGuard lock(world->worldLock);
			RE::bhkPickData pick;
			pick.rayInput.from = from * worldScale;
			pick.rayInput.to = to * worldScale;
			pick.rayInput.filterInfo = losFilter;
			pick.ray = (to - from) * worldScale;
			return !(world->PickObject(pick) && pick.rayOutput.HasHit() && pick.rayOutput.hitFraction < 0.95f);
		};

		std::vector<SeatSpot> freeSeats;
		cell->ForEachReference([&](RE::TESObjectREFR* r) {
			auto* base = r ? r->GetBaseObject() : nullptr;
			if (!base || base->GetFormType() != RE::FormType::Furniture || r->IsDisabled()) return RE::BSContainer::ForEachResult::kContinue;
			if (base->GetFormID() == V::SitCrossLeggedMarker || Forms::IsPrayerMarker(base->GetFormID())) return RE::BSContainer::ForEachResult::kContinue;
			if (isTemple && (r->GetFormID() == kDinyaSeat || r->GetFormID() == kBriehlSeat)) return RE::BSContainer::ForEachResult::kContinue;
			auto* root = r->Get3D();
			auto* node = root ? root->GetExtraData<RE::BSFurnitureMarkerNode>("FRN") : nullptr;
			if (!node) return RE::BSContainer::ForEachResult::kContinue;
			for (auto& m : node->markers) {
				if (!m.animationType.any(RE::BSFurnitureMarker::AnimationType::kSit)) continue;
				const auto mp = MarkerWorld(r, m);
				const float dA = mp.GetDistance(posA);
				const float dB = mp.GetDistance(posB);
				if (std::min(dA, dB) > a_radius) continue;
				if (!isTemple && !hasLineOfSight(dA <= dB ? posA : posB, mp)) continue;
				const bool taken = std::ranges::any_of(seatedOthers, [&](const RE::NiPoint3& sp) { return sp.GetDistance(mp) < 45.0f; });
				if (!taken) {
					freeSeats.push_back({ r->GetFormID(), mp, r->GetAngleZ() + m.heading });
				}
			}
			return RE::BSContainer::ForEachResult::kContinue;
		});
		return freeSeats;
	}

	std::optional<std::size_t> CountReachableFreeSeats(RE::TESObjectREFR* a_sideA, RE::TESObjectREFR* a_sideB, float a_radius,
		const std::vector<RE::FormID>& a_guests, bool a_ignoreOccupied)
	{
		auto seats = FindReachableFreeSeats(a_sideA, a_sideB, a_radius, a_guests, a_ignoreOccupied);
		if (!seats) return std::nullopt;
		logger::info("Reachable free seats within {:.0f} of guest sides: {}", a_radius, seats->size());
		return seats->size();
	}
}
