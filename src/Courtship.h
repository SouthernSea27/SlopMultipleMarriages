#pragma once

// Second and later marriages (the first one stays vanilla): Maramal's permission and donation, the
// engagement, the wedding planner (venue, officiant, guests), the wedding quest SMMWed with its copied
// vanilla ceremony scene, and the "Mark Wedding Venue" power.
namespace MM
{
	struct SeatSpot
	{
		RE::NiPoint3 pos{};
		float        heading{ 0.0f };
	};

	struct Venue
	{
		std::string                name;
		std::array<RE::FormID, 6>  markers{};       // center, officiant, lover, guest side A, guest side B, player spot
		std::vector<SeatSpot>      floorSeats;      // pre-arranged floor seats computed when marking the venue
		std::uint32_t              realSeatCount{ 0 };
	};

	struct CourtshipStatus
	{
		RE::FormID  fianceID{ 0 };
		std::string fiance;
		std::string receptionSpouse;
		int         stage{ 0 };            // see Courtship::Stage
		float       ceremonyDay{ 0.0f };
		std::string venue;
		std::string officiant;
		bool        maramalFound{ false };
		bool        papyrusUtil{ false };
		bool        vanillaUsed{ false };  // the vanilla marriage is taken (married or engaged the vanilla way)
		bool        vanillaEngaged{ false };
		bool        vanillaAvailable{ true };  // the vanilla courtship quest runs in this save
		std::string finSpouse;
		int         spouseCount{ 0 };
		int         price{ 0 };
		bool        permission{ false };
		bool        canRemarry{ false };
		float       waited{ 0.0f };
		int         guestsArrived{ 0 };
		std::vector<std::pair<std::string, std::string>> guests;   // name, why
		std::vector<std::string> venues;                          // 0 = Temple of Mara
		int         plannedVenue{ 0 };
		RE::FormID  officiantID{ 0 };
		bool        officiantIsCustom{ false };
	};

	class Courtship
	{
	public:
		enum class Stage : int { kNone = 0, kEngaged, kArranged, kGathering, kCeremony, kReception };

		static Courtship& Get();

		// game thread
		void OnDataLoaded();
		void OnGameLoaded();
		void Update(float a_dt = 1.0f);                        // 1 s tick
		void OnInfo(RE::Actor* a_speaker, RE::FormID a_localInfo);
		void OnSpellCast(RE::FormID a_spell);
		void OnReceptionSpouseMoved(RE::FormID a_spouse);
		void EndReception();
		void SummonMaramal();
		void ClearEngagement(bool a_notify);
		void AddAmulet();
		void Arrange();                                        // planner button (or Maramal's line)
		void ResetVanillaMarriage();
		void SetPlannedVenue(int a_index);
		void SetOfficiant(RE::FormID a_ref);
		void ForgetVenue(int a_index);                         // 1.. (the temple can't be removed)
		void PreviewVenue(int a_index);                        // toggle 20s glowing preview orbs at the venue
		void RefreshGlobals();                                 // re-sync courtship globals (e.g. after divorce debt changes)
		std::int32_t TakeVanillaArrangementGold();             // consume gold snapshot locked at vanilla wedding arrangement

		// any thread
		[[nodiscard]] RE::Actor*      Fiance() const;
		[[nodiscard]] CourtshipStatus Status() const;
		[[nodiscard]] bool            IsWeddingActive() const;

		void Save(SKSE::SerializationInterface* a_intfc) const;
		void Load(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version);
		void Revert();

	private:
		void Engage(RE::Actor* a_actor, bool a_bypassDebtCheck = false);
		void PayPermission();
		void BeginGathering();
		void StartCeremony();
		void FinishCeremony(bool a_married);
		void PutOff(const char* a_why);
		void SyncGlobals();
		void RefreshStatus();
		void MarkVenue();
		void PlanVenueSeating(const std::array<RE::TESObjectREFR*, 6>& a_m, std::uint32_t& a_outRealSeats, std::vector<SeatSpot>& a_outFloorSeats) const;
		void ShowVenuePreview(int a_index, bool a_allowToggleOff);
		void ClearPreviewOrbs();
		void RetryPendingOrbCleanup();
		void PlaceDeferredParty(const std::array<RE::TESObjectREFR*, 6>& a_m);
		void ApplySeatLimit();
		void ApplyGuestPackages(bool a_skipFollowers = false, bool a_reset = true);
		void ReleaseGuestPackages();
		void ApplyFollowerBehavior(const std::array<RE::TESObjectREFR*, 6>& a_m, bool a_reset = true);
		void ReleaseFollowerBehavior();
		void ReleaseGuests();
		void PlaceGroundSitMarkers(const std::array<RE::TESObjectREFR*, 6>& a_m, std::size_t a_count, const std::vector<RE::NiPoint3>* a_avoid = nullptr);
		void CleanupGroundMarkers(bool a_defer = false, std::vector<RE::FormID> a_reevalAfter = {});
		void DeleteGroundMarkersNow(const std::vector<RE::FormID>& a_ids);
		void RetryPendingGroundCleanup();
		void DisablePrayerMarkersNear(const std::array<RE::TESObjectREFR*, 6>& a_m);
		void RestorePrayerMarkers();
		void RetryPendingPrayerRestore();
		void SpreadJammedGuests(const std::array<RE::TESObjectREFR*, 6>& a_m);
		void HelpUnseatedSitters(const std::array<RE::TESObjectREFR*, 6>& a_m);
		void LogUnseatedSitters(const std::array<RE::TESObjectREFR*, 6>& a_m, const char* a_phase) const;
		[[nodiscard]] bool IsGuestSideA(std::size_t a_index) const;
		[[nodiscard]] std::vector<RE::FormID> ActiveSitters() const;
		bool ResolveVenue(int a_index, std::array<RE::TESObjectREFR*, 6>& a_out) const;
		[[nodiscard]] RE::Actor* Officiant() const;
		[[nodiscard]] std::vector<Venue> AllVenues() const;   // temple first

		mutable std::recursive_mutex lock_;
		RE::FormID              fiance_{ 0 };
		RE::FormID              receptionSpouse_{ 0 };
		Stage                   stage_{ Stage::kNone };
		float                   ceremonyDay_{ 0.0f };
		bool                    permission_{ false };
		std::vector<Venue>      venues_;                       // marked with the power (temple not stored)
		int                     plannedVenue_{ 0 };
		RE::FormID              officiant_{ 0 };               // 0 = Maramal
		int                     venue_{ 0 };                   // venue of the arranged wedding
		std::int32_t            arrangementGold_{ -1 };        // player gold locked when wedding was arranged (-1 = unset)
		std::int32_t            vanillaArrangementGold_{ -1 }; // player gold locked when vanilla wedding was arranged (-1 = unset)
		std::vector<RE::FormID> guests_;
		std::vector<std::uint32_t> guestSlots_;                // alias ID parallel to guests_
		std::vector<std::pair<std::string, std::string>> guestNames_;
		std::vector<RE::FormID> followerSteered_;              // active followers steered during wedding
		std::vector<std::uint32_t> followerSlots_;             // alias ID parallel to followerSteered_ (0 = existing guest slot)
		std::unordered_set<RE::FormID> guestSteered_;          // guests with active wedding package overrides
		std::vector<RE::FormID> groundMarkers_;                // temporary SitCrossLeggedMarker refs for overflow guests
		std::vector<RE::FormID> deferredMarkers_;              // markers waiting for the deferred delete timer (still saved!)
		std::vector<RE::FormID> pendingCleanupMarkers_;        // markers that couldn't be looked up yet (retried on load/tick)
		std::vector<RE::FormID> disabledPrayerMarkers_;        // prayer furniture temporarily disabled during gathering/ceremony
		std::vector<RE::FormID> pendingRestorePrayerMarkers_;  // prayer furniture that couldn't be looked up yet on restore

		// runtime
		float                   waited_{ 0.0f };
		float                   altarWait_{ 0.0f };
		int                     arrived_{ 0 };
		float                   ceremonyTime_{ 0.0f };
		float                   receptionTime_{ 0.0f };
		bool                    readyNotified_{ false };
		bool                    settleNotified_{ false };
		bool                    gatheringCloseTriggered_{ false };
		bool                    missingPrincipalNotified_{ false };
		bool                    arrangedBlockLogged_{ false };
		bool                    debtHoldNotified_{ false };
		bool                    closingSpeechDone_{ false };
		bool                    receptionCelebrated_{ false };
		bool                    groundMarkersPlaced_{ false };
		std::size_t             groundMarkersTargetSitters_{ 0 };
		std::size_t             venueRealSeats_{ 0 };
		std::unordered_set<RE::FormID> deferredPlace_;         // officiant/fiance/guests skipped due to combat or dialogue
		std::unordered_set<RE::FormID> strippedHomeSpouses_;   // spouse officiants whose home packages were stripped during gathering
		std::vector<RE::FormID> previewOrbs_;
		std::vector<RE::FormID> pendingCleanupOrbs_;           // preview orbs that couldn't be looked up yet (retried on load/tick)
		float                   previewTimer_{ 0.0f };
		int                     previewVenue_{ -1 };
		RE::FormID              previewCell_{ 0 };
		bool                    previewIsInterior_{ false };
		RE::FormID              previewWorld_{ 0 };
		RE::NiPoint3            previewCenter_{};
		RE::NiPoint3            officiantLastPos_{};
		int                     officiantStuckTicks_{ 0 };
		std::unordered_map<RE::FormID, RE::NiPoint3> guestLastPos_;
		std::unordered_map<RE::FormID, int>          guestStuckTicks_;
		struct HelpSitterState
		{
			RE::NiPoint3 lastPos{};
			bool         hasPos{ false };
			float        unseatedSince{ -1.0f };
			float        lastHelpAt{ -1.0f };
			int          attempts{ 0 };
			bool         sitRemoved{ false };
		};

		float                                           sitterClock_{ 0.0f };
		std::unordered_map<RE::FormID, HelpSitterState> helpSitterState_;
		RE::FormID                                   ceremonySpouse_{ 0 };
		CourtshipStatus         cachedStatus_{};
	};
}
