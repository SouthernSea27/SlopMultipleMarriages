#pragma once

// Every form Slop Multiple Marriages touches, resolved once at kDataLoaded.
namespace MM::Forms
{
	inline constexpr auto PluginName = "SlopMultipleMarriages.esp"sv;
	inline constexpr auto HearthFires = "HearthFires.esm"sv;

	// SlopMultipleMarriages.esp local FormIDs (ESL range), see tools/gen_esp.py
	namespace Local
	{
		inline constexpr RE::FormID SpouseFaction = 0x800;
		inline constexpr RE::FormID MealReadyFaction = 0x801;
		inline constexpr RE::FormID IncomeReadyFaction = 0x802;
		inline constexpr RE::FormID Enabled = 0x804;
		inline constexpr RE::FormID CourtQuest = 0x805;
		inline constexpr RE::FormID FianceFaction = 0x806;
		inline constexpr RE::FormID AskedFaction = 0x807;
		inline constexpr RE::FormID NewlywedFaction = 0x808;
		inline constexpr RE::FormID HasFiance = 0x809;
		inline constexpr RE::FormID Scheduled = 0x80A;
		inline constexpr RE::FormID SandboxHere = 0x80F;
		inline constexpr RE::FormID GuestFaction = 0x810;
		inline constexpr RE::FormID WeddingQuest = 0x811;
		inline constexpr RE::FormID CanRemarry = 0x812;
		inline constexpr RE::FormID Price = 0x813;
		inline constexpr RE::FormID Permission = 0x814;
		inline constexpr RE::FormID VanillaSpouseFaction = 0x815;
		inline constexpr RE::FormID OwnBreezehome = 0x816;   // .. 0x81A: Honeyside, Proudspire, Vlindrel, Hjerim
		inline constexpr RE::FormID HasAnnulmentDebt = 0x81B;
		inline constexpr RE::FormID WedPhase = 0x81C;
		inline constexpr RE::FormID WeddingScene = 0x820;
		inline constexpr RE::FormID OfficiantTravelPkg = 0x821;
		inline constexpr RE::FormID LoverTravelPkg = 0x822;
		inline constexpr RE::FormID ForceGreetPkg = 0x824;
		inline constexpr RE::FormID GuestSitAPkg = 0x825;
		inline constexpr RE::FormID GuestSitBPkg = 0x826;
		inline constexpr RE::FormID GuestStandAPkg = 0x827;
		inline constexpr RE::FormID GuestStandBPkg = 0x828;
		inline constexpr RE::FormID FollowerWaitPkg = 0x829;
		inline constexpr RE::FormID VenuePower = 0x831;
		inline constexpr RE::FormID AnnulmentNote = 0x832;
		inline constexpr RE::FormID ThugContract = 0x833;
		inline constexpr RE::FormID MessengerNPC = 0x860;
		inline constexpr RE::FormID MessengerQuest = 0x861;
		inline constexpr RE::FormID MessengerForceGreetPkg = 0x862;
		inline constexpr RE::FormID MessengerLeavePkg = 0x863;
		inline constexpr RE::FormID MessengerByeTopic = 0x867;
	}

	// SMMWed alias IDs (see tools/gen_esp.py)
	namespace Alias
	{
		inline constexpr std::uint32_t Lover = 0, Officiant = 1, Player = 14, Center = 15, OfficiantMarker = 16,
		                               LoverMarker = 17, SideA = 18, SideB = 19, PlayerSpot = 20, GuestFirst = 21, GuestCount = 40,
		                               FollowerWaitFirst = GuestFirst + GuestCount, FollowerWaitCount = 16;
		inline constexpr std::uint32_t WitnessA[] = { 2, 4, 5 };
		inline constexpr std::uint32_t WitnessB[] = { 6, 7, 8 };
	}
	namespace Stage
	{
		inline constexpr std::uint16_t Engaged = 0, Arranged = 10, Day = 20, Vows = 30, Married = 100, WalkedOut = 150, Done = 200;
	}

	// Skyrim.esm (Mutagen.Bethesda.FormKeys.SkyrimSE)
	namespace Vanilla
	{
		inline constexpr RE::FormID RelationshipMarriage = 0x00074793;
		inline constexpr RE::FormID RelationshipMarriageWedding = 0x0007404E;
		inline constexpr RE::FormID RelationshipMarriageFIN = 0x00021382;
		inline constexpr RE::FormID RelationshipMarriageBreakUp = 0x0007431B;
		inline constexpr RE::FormID PotentialMarriageFaction = 0x00019809;
		inline constexpr RE::FormID MarriageExcludedFaction = 0x00047A01;
		inline constexpr RE::FormID PlayerMarriedFaction = 0x000C6472;
		inline constexpr RE::FormID PlayerBedOwnership = 0x000F2073;
		inline constexpr RE::FormID AmuletOfMara = 0x000C891B;     // ReligiousMaraLove
		inline constexpr RE::FormID BondOfMatrimony = 0x000C5809;  // MarriageBondofMatrimony
		inline constexpr RE::FormID FoodMarriageMeal = 0x000CD614;
		inline constexpr RE::FormID SitCrossLeggedMarker = 0x000C4EFD;  // SitCrossLeggedMarker (FURN)
		inline constexpr RE::FormID PrayCrouchedMarker = 0x000F11E9;
		inline constexpr RE::FormID PrayCrouchedSandboxMarker = 0x000F9AA2;
		inline constexpr RE::FormID BlessingKneelMarker = 0x000F11F1;
		inline constexpr RE::FormID BlessingKneelSandboxMarker = 0x000F9AA1;
		inline constexpr RE::FormID KneelingMarker = 0x000E8E4E;
		inline constexpr RE::FormID PreviewOfficiantOrb = 0x00072759;   // LightSpellLightStatic (LIGH, glowing Magelight orb)
		inline constexpr RE::FormID PreviewCoupleOrb = 0x0002EB11;      // FXGlowFillRoundBrt (STAT)
		inline constexpr RE::FormID PreviewSeatOrb = 0x0002EB0E;        // FXGlowFillRoundMid (STAT)
		inline constexpr RE::FormID IdleApplaud2 = 0x000D8730;
		inline constexpr RE::FormID IdleApplaud3 = 0x000D8731;
		inline constexpr RE::FormID IdleApplaud4 = 0x000D8732;
		inline constexpr RE::FormID IdleApplaud5 = 0x000D8733;
		inline constexpr RE::FormID SpectatorClap = 0x00066375;
		inline constexpr RE::FormID SpectatorCheer = 0x00066374;
		inline constexpr RE::FormID MarriageRested = 0x000CDA1D;  // Lover's Comfort
		inline constexpr RE::FormID Gold001 = 0x0000000F;
		inline constexpr RE::FormID SandboxCurrentLocation1024 = 0x000BFB6B;  // also SFF's wait/home package
		inline constexpr RE::FormID MaramalRef = 0x00019DD5;
		inline constexpr RE::FormID TempleOfMaraCell = 0x00016BD7;
		inline constexpr RE::FormID PriestMarker = 0x00047A14;         // MarriagePriestMarkerREF
		inline constexpr RE::FormID LoverMarker = 0x00047A15;          // MarriageLoverMarkerREF
		inline constexpr RE::FormID AltarRef = 0x000EB385;             // wedding quest alias "Altar"
		inline constexpr RE::FormID PlayerAltarMarker = 0x000FF7EC;    // where the player walks to
		inline constexpr RE::FormID XMarkerHeading = 0x00000034;
		inline constexpr RE::FormID PkgCeremonyPriest = 0x00047A17;    // MarriageCeremonyPriestTravelPackage
		inline constexpr RE::FormID PkgCeremonyLover = 0x00047A18;     // MarriageCeremonyLoverTravelPackage
		// wedding guests
		inline constexpr RE::FormID PkgPlayerWitnessSit = 0x000C5807;
		inline constexpr RE::FormID PkgLoverWitnessSit = 0x000C5808;
		inline constexpr RE::FormID PkgDinyaWedding = 0x000C5805;
		inline constexpr RE::FormID PkgBriehlWitness = 0x000C5806;
		inline constexpr RE::FormID PlayerSideMarker = 0x000FF7ED;
		inline constexpr RE::FormID LoverSideMarker = 0x000FF7EE;
		inline constexpr RE::FormID DinyaRef = 0x00019DD6;
		inline constexpr RE::FormID BriehlRef = 0x000585FC;
		inline constexpr RE::FormID PotentialFollowerFaction = 0x0005C84D;
		inline constexpr RE::FormID CurrentFollowerFaction = 0x0005C84E;
		inline constexpr RE::FormID DialogueFollowerQuest = 0x000750BA;
		inline constexpr RE::FormID PlayerHousecarlFaction = 0x000A2C8D;
		inline constexpr RE::FormID JobJarlFaction = 0x00050920;
		inline constexpr RE::FormID JobStewardFaction = 0x00050922;
		inline constexpr RE::FormID FavorJarlsMakeFriends = 0x00087E24;
		inline constexpr RE::FormID WICourierQuest = 0x00039F82;
		inline constexpr RE::FormID WICourierContainerRef = 0x00039FB9;
		inline constexpr RE::FormID WICourierItemCount = 0x00039FBB;
		inline constexpr RE::FormID HiredThugBase = 0x00035B5E;
		inline constexpr RE::FormID HiredThugNord = 0x000D783B;
		inline constexpr RE::FormID RiftCrimeFaction = 0x0002816B;

		// Player houses: spouse sandbox packages and locations
		inline constexpr RE::FormID PkgWhiterun = 0x000C5800;
		inline constexpr RE::FormID PkgWhiterunSleep = 0x000F13DA;
		inline constexpr RE::FormID PkgRiften = 0x000C5804;
		inline constexpr RE::FormID PkgSolitude = 0x000C5803;
		inline constexpr RE::FormID PkgMarkarth = 0x000C5801;
		inline constexpr RE::FormID PkgWindhelm = 0x000C5802;
		inline constexpr RE::FormID LocBreezehome = 0x0001F86F;
		inline constexpr RE::FormID LocHoneyside = 0x0005E0FD;
		inline constexpr RE::FormID LocProudspire = 0x00020098;
		inline constexpr RE::FormID LocVlindrel = 0x0001F313;
		inline constexpr RE::FormID LocHjerim = 0x00020555;
		inline constexpr RE::FormID KeyBreezehome = 0x00093B08;
		inline constexpr RE::FormID KeyHoneyside = 0x000A7B36;
		inline constexpr RE::FormID KeyProudspire = 0x000A7B37;
		inline constexpr RE::FormID KeyVlindrel = 0x00094391;
		inline constexpr RE::FormID KeyHjerim = 0x00021679;
	}

	// Slop Follower Framework
	inline constexpr auto SFFPlugin = "SFF.esp"sv;
	inline constexpr RE::FormID SFFManagedFaction = 0x801;

	// HearthFires.esm local IDs
	namespace Hearth
	{
		inline constexpr RE::FormID House1Sleep = 0x018472;  // Lakeview Manor
		inline constexpr RE::FormID House1Sandbox = 0x0068F0;
		inline constexpr RE::FormID House2Sleep = 0x018486;  // Windstad Manor
		inline constexpr RE::FormID House2Sandbox = 0x018482;
		inline constexpr RE::FormID House3Sleep = 0x018489;  // Heljarchen Hall
		inline constexpr RE::FormID House3Sandbox = 0x018485;
		inline constexpr RE::FormID House1Loc = 0x00308A;
		inline constexpr RE::FormID House2Loc = 0x005209;
		inline constexpr RE::FormID House3Loc = 0x00520A;
	}

	enum class Home : std::int32_t
	{
		kVanilla = -1,  // (pre-1.0 saves only) treated as kOwnHome
		kOwnHome = 0,   // their normal life (default AI)
		kBreezehome,
		kHoneyside,
		kProudspire,
		kVlindrel,
		kHjerim,
		kLakeview,
		kWindstad,
		kHeljarchen,
		kStayHere,      // sandbox around wherever they are when this is chosen
		kTotal
	};

	inline constexpr const char* HomeNames[] = {
		"Their own home (normal life)", "Breezehome (Whiterun)", "Honeyside (Riften)", "Proudspire Manor (Solitude)",
		"Vlindrel Hall (Markarth)", "Hjerim (Windhelm)", "Lakeview Manor (Falkreath)", "Windstad Manor (Hjaalmarch)",
		"Heljarchen Hall (The Pale)", "Stay where they are now"
	};

	inline const char* HomeName(Home a_home)
	{
		const auto i = static_cast<std::int32_t>(a_home);
		return i >= 0 && i < static_cast<std::int32_t>(Home::kTotal) ? HomeNames[i] : "?";
	}

	inline bool IsPlayerHouse(Home a_home)
	{
		return a_home >= Home::kBreezehome && a_home <= Home::kHeljarchen;
	}

	struct HomeData
	{
		RE::TESPackage*  sandbox{ nullptr };
		RE::TESPackage*  sleep{ nullptr };
		RE::BGSLocation* location{ nullptr };
		RE::TESKey*      key{ nullptr };
	};

	struct Resolved
	{
		// SlopMultipleMarriages.esp
		RE::TESFaction* spouseFaction{ nullptr };
		RE::TESFaction* mealReadyFaction{ nullptr };
		RE::TESFaction* incomeReadyFaction{ nullptr };
		RE::TESFaction* fianceFaction{ nullptr };
		RE::TESFaction* askedFaction{ nullptr };
		RE::TESFaction* newlywedFaction{ nullptr };
		RE::TESFaction* vanillaSpouseFaction{ nullptr };
		RE::TESGlobal*  enabled{ nullptr };
		RE::TESGlobal*  hasFiance{ nullptr };
		RE::TESGlobal*  scheduled{ nullptr };
		RE::TESGlobal*  canRemarry{ nullptr };
		RE::TESGlobal*  price{ nullptr };
		RE::TESGlobal*  permission{ nullptr };
		RE::TESGlobal*  hasAnnulmentDebt{ nullptr };
		RE::TESGlobal*  wedPhase{ nullptr };
		std::array<RE::TESGlobal*, 5> ownHouse{};   // Breezehome, Honeyside, Proudspire, Vlindrel, Hjerim
		RE::TESQuest*   courtQuest{ nullptr };
		RE::BGSScene*   weddingScene{ nullptr };
		RE::TESPackage* officiantTravelPkg{ nullptr };
		RE::TESPackage* loverTravelPkg{ nullptr };
		RE::TESPackage* forceGreetPkg{ nullptr };
		RE::TESPackage* guestSitAPkg{ nullptr };
		RE::TESPackage* guestSitBPkg{ nullptr };
		RE::TESPackage* guestStandAPkg{ nullptr };
		RE::TESPackage* guestStandBPkg{ nullptr };
		RE::TESPackage* followerWaitPkg{ nullptr };
		RE::SpellItem*  venuePower{ nullptr };
		RE::TESBoundObject* annulmentNote{ nullptr };
		RE::TESBoundObject* thugContract{ nullptr };
		RE::TESNPC*     messengerNPC{ nullptr };
		RE::TESQuest*   messengerQuest{ nullptr };
		RE::TESPackage* messengerForceGreetPkg{ nullptr };
		RE::TESPackage* messengerLeavePkg{ nullptr };
		RE::TESTopic*   messengerByeTopic{ nullptr };
		RE::FormID      fileBase{ 0 };     // full FormID of local 0x000 (ESL prefix)

		// Skyrim.esm
		RE::TESQuest*       marriage{ nullptr };
		RE::TESQuest*       wedding{ nullptr };
		RE::TESQuest*       fin{ nullptr };
		RE::TESQuest*       breakUp{ nullptr };
		RE::TESFaction*     potentialMarriage{ nullptr };
		RE::TESFaction*     marriageExcluded{ nullptr };
		RE::TESFaction*     playerMarried{ nullptr };
		RE::TESFaction*     playerBedOwnership{ nullptr };
		RE::TESBoundObject* amuletOfMara{ nullptr };
		RE::TESBoundObject* bondOfMatrimony{ nullptr };
		RE::TESBoundObject* meal{ nullptr };
		RE::TESBoundObject* sitCrossLegged{ nullptr };
		RE::TESBoundObject* previewOfficiantOrb{ nullptr };
		RE::TESBoundObject* previewCoupleOrb{ nullptr };
		RE::TESBoundObject* previewSeatOrb{ nullptr };
		RE::SpellItem*      loversComfort{ nullptr };
		RE::TESBoundObject* gold{ nullptr };
		RE::TESPackage*     stayHere{ nullptr };      // SMM_SandboxHere (own copy, not shared with SFF)
		RE::TESPackage*     vanillaSandbox{ nullptr };
		RE::TESObjectCELL*  templeCell{ nullptr };
		RE::TESFaction*     guestFaction{ nullptr };
		RE::TESQuest*       weddingQuest{ nullptr };   // SMMWed: engagement journal, venue aliases, guests, ceremony scene
		RE::TESQuest*       wiCourierQuest{ nullptr };
		RE::TESObjectREFR*  wiCourierContainer{ nullptr };
		RE::TESGlobal*      wiCourierItemCount{ nullptr };
		RE::TESQuest*       dialogueFollowerQuest{ nullptr };
		RE::TESFaction*     potentialFollowerFaction{ nullptr };
		RE::TESFaction*     riftCrimeFaction{ nullptr };
		RE::TESBoundObject* thugBase{ nullptr };
		RE::TESBoundObject* thugFallback{ nullptr };
		std::vector<RE::TESIdleForm*> cheerIdles;

		// SFF.esp (optional)
		RE::TESFaction*     sffManaged{ nullptr };

		std::array<HomeData, static_cast<std::size_t>(Home::kTotal)> homes{};

		bool pluginLoaded{ false };
		bool hearthFires{ false };
		std::vector<std::string> missingOwnForms;

		[[nodiscard]] const HomeData* GetHome(Home a_home) const
		{
			const auto i = static_cast<std::int32_t>(a_home);
			return i > 0 && i < static_cast<std::int32_t>(Home::kTotal) ? &homes[static_cast<std::size_t>(i)] : nullptr;
		}
	};

	Resolved& Get();

	RE::Actor* Maramal();
	bool       IsOwnForm(RE::FormID a_id);   // record from SlopMultipleMarriages.esp
	RE::FormID LocalID(RE::FormID a_id);
	bool      Load();  // false if SlopMultipleMarriages.esp is missing

	// Every distinct package Slop Multiple Marriages may apply as an override (for clean removal).
	std::vector<RE::TESPackage*> AllHomePackages();

	inline bool IsPrayerMarker(RE::FormID a_baseID)
	{
		return a_baseID == Vanilla::PrayCrouchedMarker ||
		       a_baseID == Vanilla::PrayCrouchedSandboxMarker ||
		       a_baseID == Vanilla::BlessingKneelMarker ||
		       a_baseID == Vanilla::BlessingKneelSandboxMarker ||
		       a_baseID == Vanilla::KneelingMarker;
	}
}
