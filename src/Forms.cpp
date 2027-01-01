#include "Forms.h"

namespace MM::Forms
{
	Resolved& Get()
	{
		static Resolved r;
		return r;
	}

	template <class T>
	static T* LookupVanilla(RE::FormID a_id)
	{
		auto* form = RE::TESForm::LookupByID<T>(a_id);
		if (!form) {
			logger::warn("Vanilla form {:08X} not found or wrong type", a_id);
		}
		return form;
	}

	bool Load()
	{
		auto& r = Get();
		auto* dh = RE::TESDataHandler::GetSingleton();

		using namespace Vanilla;
		r.marriage = LookupVanilla<RE::TESQuest>(RelationshipMarriage);
		r.wedding = LookupVanilla<RE::TESQuest>(RelationshipMarriageWedding);
		r.fin = LookupVanilla<RE::TESQuest>(RelationshipMarriageFIN);
		r.breakUp = LookupVanilla<RE::TESQuest>(RelationshipMarriageBreakUp);
		r.potentialMarriage = LookupVanilla<RE::TESFaction>(PotentialMarriageFaction);
		r.marriageExcluded = LookupVanilla<RE::TESFaction>(MarriageExcludedFaction);
		r.playerMarried = LookupVanilla<RE::TESFaction>(PlayerMarriedFaction);
		r.playerBedOwnership = LookupVanilla<RE::TESFaction>(PlayerBedOwnership);
		r.amuletOfMara = LookupVanilla<RE::TESBoundObject>(AmuletOfMara);
		r.bondOfMatrimony = LookupVanilla<RE::TESBoundObject>(BondOfMatrimony);
		r.meal = LookupVanilla<RE::TESBoundObject>(FoodMarriageMeal);
		r.sitCrossLegged = LookupVanilla<RE::TESBoundObject>(SitCrossLeggedMarker);
		r.previewOfficiantOrb = LookupVanilla<RE::TESBoundObject>(PreviewOfficiantOrb);
		r.previewCoupleOrb = LookupVanilla<RE::TESBoundObject>(PreviewCoupleOrb);
		r.previewSeatOrb = LookupVanilla<RE::TESBoundObject>(PreviewSeatOrb);
		r.loversComfort = LookupVanilla<RE::SpellItem>(MarriageRested);
		r.gold = LookupVanilla<RE::TESBoundObject>(Gold001);
		r.cheerIdles.clear();
		for (const auto idleId : { IdleApplaud2, IdleApplaud3, IdleApplaud4, IdleApplaud5, SpectatorClap, SpectatorCheer }) {
			if (auto* idle = LookupVanilla<RE::TESIdleForm>(idleId)) r.cheerIdles.push_back(idle);
		}
		r.vanillaSandbox = LookupVanilla<RE::TESPackage>(SandboxCurrentLocation1024);
		r.templeCell = LookupVanilla<RE::TESObjectCELL>(TempleOfMaraCell);
		r.wiCourierQuest = LookupVanilla<RE::TESQuest>(WICourierQuest);
		r.wiCourierContainer = LookupVanilla<RE::TESObjectREFR>(WICourierContainerRef);
		r.wiCourierItemCount = LookupVanilla<RE::TESGlobal>(WICourierItemCount);
		r.dialogueFollowerQuest = LookupVanilla<RE::TESQuest>(DialogueFollowerQuest);
		r.potentialFollowerFaction = LookupVanilla<RE::TESFaction>(PotentialFollowerFaction);
		r.riftCrimeFaction = LookupVanilla<RE::TESFaction>(RiftCrimeFaction);
		r.thugBase = LookupVanilla<RE::TESBoundObject>(HiredThugBase);
		r.thugFallback = LookupVanilla<RE::TESBoundObject>(HiredThugNord);
		r.sffManaged = dh && dh->LookupModByName(SFFPlugin) ? dh->LookupForm<RE::TESFaction>(SFFManagedFaction, SFFPlugin) : nullptr;
		if (r.sffManaged) logger::info("Slop Follower Framework detected");

		auto set = [&](Home a_home, RE::FormID a_sandbox, RE::FormID a_sleep, RE::FormID a_loc, RE::FormID a_key) {
			auto& h = r.homes[static_cast<std::size_t>(a_home)];
			h.sandbox = a_sandbox ? LookupVanilla<RE::TESPackage>(a_sandbox) : nullptr;
			h.sleep = a_sleep ? LookupVanilla<RE::TESPackage>(a_sleep) : nullptr;
			h.location = a_loc ? LookupVanilla<RE::BGSLocation>(a_loc) : nullptr;
			h.key = a_key ? LookupVanilla<RE::TESKey>(a_key) : nullptr;
		};
		set(Home::kBreezehome, PkgWhiterun, PkgWhiterunSleep, LocBreezehome, KeyBreezehome);
		set(Home::kHoneyside, PkgRiften, 0, LocHoneyside, KeyHoneyside);
		set(Home::kProudspire, PkgSolitude, 0, LocProudspire, KeyProudspire);
		set(Home::kVlindrel, PkgMarkarth, 0, LocVlindrel, KeyVlindrel);
		set(Home::kHjerim, PkgWindhelm, 0, LocHjerim, KeyHjerim);

		r.hearthFires = dh && dh->LookupModByName(HearthFires) != nullptr;
		if (r.hearthFires) {
			auto hf = [&](Home a_home, RE::FormID a_sandbox, RE::FormID a_sleep, RE::FormID a_loc) {
				auto& h = r.homes[static_cast<std::size_t>(a_home)];
				h.sandbox = dh->LookupForm<RE::TESPackage>(a_sandbox, HearthFires);
				h.sleep = dh->LookupForm<RE::TESPackage>(a_sleep, HearthFires);
				h.location = dh->LookupForm<RE::BGSLocation>(a_loc, HearthFires);
				if (!h.sandbox) logger::warn("HearthFires spouse package {:06X} not found", a_sandbox);
			};
			hf(Home::kLakeview, Hearth::House1Sandbox, Hearth::House1Sleep, Hearth::House1Loc);
			hf(Home::kWindstad, Hearth::House2Sandbox, Hearth::House2Sleep, Hearth::House2Loc);
			hf(Home::kHeljarchen, Hearth::House3Sandbox, Hearth::House3Sleep, Hearth::House3Loc);
		}

		r.missingOwnForms.clear();
		if (!dh || !dh->LookupModByName(PluginName)) {
			logger::error("{} is not loaded; dialogue and spouse factions are unavailable", PluginName);
			r.pluginLoaded = false;
			return false;
		}

		auto look = [&]<class T>(RE::FormID a_local, const char* a_name) -> T* {
			auto* f = dh->LookupForm<T>(a_local, PluginName);
			if (!f) {
				logger::error("{}: form {:03X} ({}) missing or wrong type", PluginName, a_local, a_name);
				r.missingOwnForms.push_back(fmt::format("{} (0x{:03X})", a_name, a_local));
			}
			return f;
		};
		using namespace Local;
		r.spouseFaction = look.template operator()<RE::TESFaction>(SpouseFaction, "SpouseFaction");
		r.mealReadyFaction = look.template operator()<RE::TESFaction>(MealReadyFaction, "MealReadyFaction");
		r.incomeReadyFaction = look.template operator()<RE::TESFaction>(IncomeReadyFaction, "IncomeReadyFaction");
		r.fianceFaction = look.template operator()<RE::TESFaction>(FianceFaction, "FianceFaction");
		r.askedFaction = look.template operator()<RE::TESFaction>(AskedFaction, "AskedFaction");
		r.newlywedFaction = look.template operator()<RE::TESFaction>(NewlywedFaction, "NewlywedFaction");
		r.vanillaSpouseFaction = look.template operator()<RE::TESFaction>(VanillaSpouseFaction, "VanillaSpouseFaction");
		r.enabled = look.template operator()<RE::TESGlobal>(Enabled, "Enabled");
		r.hasFiance = look.template operator()<RE::TESGlobal>(HasFiance, "HasFiance");
		r.scheduled = look.template operator()<RE::TESGlobal>(Scheduled, "Scheduled");
		r.canRemarry = look.template operator()<RE::TESGlobal>(CanRemarry, "CanRemarry");
		r.price = look.template operator()<RE::TESGlobal>(Price, "Price");
		r.permission = look.template operator()<RE::TESGlobal>(Permission, "Permission");
		r.hasAnnulmentDebt = look.template operator()<RE::TESGlobal>(HasAnnulmentDebt, "HasAnnulmentDebt");
		r.wedPhase = look.template operator()<RE::TESGlobal>(WedPhase, "WedPhase");
		constexpr const char* kHouseNames[5] = { "OwnBreezehome", "OwnHoneyside", "OwnProudspire", "OwnVlindrel", "OwnHjerim" };
		for (std::uint32_t i = 0; i < r.ownHouse.size(); ++i) r.ownHouse[i] = look.template operator()<RE::TESGlobal>(OwnBreezehome + i, kHouseNames[i]);
		r.courtQuest = look.template operator()<RE::TESQuest>(CourtQuest, "CourtQuest");
		r.weddingScene = look.template operator()<RE::BGSScene>(WeddingScene, "WeddingScene");
		r.officiantTravelPkg = look.template operator()<RE::TESPackage>(OfficiantTravelPkg, "OfficiantTravelPkg");
		r.loverTravelPkg = look.template operator()<RE::TESPackage>(LoverTravelPkg, "LoverTravelPkg");
		r.forceGreetPkg = look.template operator()<RE::TESPackage>(ForceGreetPkg, "ForceGreetPkg");
		r.guestSitAPkg = look.template operator()<RE::TESPackage>(GuestSitAPkg, "GuestSitAPkg");
		r.guestSitBPkg = look.template operator()<RE::TESPackage>(GuestSitBPkg, "GuestSitBPkg");
		r.guestStandAPkg = look.template operator()<RE::TESPackage>(GuestStandAPkg, "GuestStandAPkg");
		r.guestStandBPkg = look.template operator()<RE::TESPackage>(GuestStandBPkg, "GuestStandBPkg");
		r.followerWaitPkg = look.template operator()<RE::TESPackage>(FollowerWaitPkg, "FollowerWaitPkg");
		r.venuePower = look.template operator()<RE::SpellItem>(VenuePower, "VenuePower");
		r.annulmentNote = look.template operator()<RE::TESObjectBOOK>(AnnulmentNote, "AnnulmentNote");
		r.thugContract = look.template operator()<RE::TESObjectBOOK>(ThugContract, "ThugContract");
		r.messengerNPC = look.template operator()<RE::TESNPC>(MessengerNPC, "MessengerNPC");
		r.messengerQuest = look.template operator()<RE::TESQuest>(MessengerQuest, "MessengerQuest");
		r.messengerForceGreetPkg = look.template operator()<RE::TESPackage>(MessengerForceGreetPkg, "MessengerForceGreetPkg");
		r.messengerLeavePkg = look.template operator()<RE::TESPackage>(MessengerLeavePkg, "MessengerLeavePkg");
		r.messengerByeTopic = look.template operator()<RE::TESTopic>(MessengerByeTopic, "MessengerByeTopic");
		r.stayHere = look.template operator()<RE::TESPackage>(SandboxHere, "SandboxHere");
		r.guestFaction = look.template operator()<RE::TESFaction>(GuestFaction, "GuestFaction");
		r.weddingQuest = look.template operator()<RE::TESQuest>(WeddingQuest, "WeddingQuest");
		r.fileBase = dh->LookupFormID(SpouseFaction, PluginName) & ~0xFFFu;

		r.pluginLoaded = r.spouseFaction != nullptr;
		logger::info("Forms resolved (plugin: {}, HearthFires: {})", r.pluginLoaded, r.hearthFires);
		return r.pluginLoaded;
	}

	RE::Actor* Maramal() { return RE::TESForm::LookupByID<RE::Actor>(Vanilla::MaramalRef); }

	bool IsOwnForm(RE::FormID a_id)
	{
		const auto base = Get().fileBase;
		return base && (a_id & ~0xFFFu) == base;
	}

	RE::FormID LocalID(RE::FormID a_id) { return a_id & 0xFFFu; }

	std::vector<RE::TESPackage*> AllHomePackages()
	{
		std::vector<RE::TESPackage*> out;
		auto& r = Get();
		auto add = [&](RE::TESPackage* p) {
			if (p && std::ranges::find(out, p) == out.end()) out.push_back(p);
		};
		for (auto& h : r.homes) {
			add(h.sandbox);
			add(h.sleep);
		}
		add(r.stayHere);
		return out;
	}
}
