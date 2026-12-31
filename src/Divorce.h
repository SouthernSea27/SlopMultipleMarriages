#pragma once

namespace MM
{
	struct DivorceDebt
	{
		enum class State : std::int32_t
		{
			kPendingCourier = 0,  // waiting ~1 in-game day before WICourier delivers annulment notice
			kCourierSent = 1,     // WICourier queued; waiting for player to receive the notice (3-day fallback)
			kGracePeriod = 2,     // player chose "Pay Maramal within 3 days"
			kDefaulted = 3,       // missed the 3-day deadline (never refused) -> thugs active, ban lifted on pay
			kRefused = 4,         // clicked "Refuse to Pay" -> +50% debt, permanent ban, thugs until paid
		};

		RE::FormID   spouse{ 0 };
		std::string  name;
		State        state{ State::kPendingCourier };
		std::int32_t amount{ 0 };
		float        triggerDay{ 0.0f };    // GameDaysPassed() when courier should be dispatched
		float        deadlineDay{ 0.0f };   // GameDaysPassed() when courier fallback or 3-day Maramal grace expires
		float        nextThugDay{ 0.0f };   // GameDaysPassed() for next wilderness thug ambush
		bool         hadMarriageFaction{ false };
		bool         hadFollowerFaction{ false };
	};

	class Divorce
	{
	public:
		static Divorce& Get();

		// game thread
		void Update(float a_dt = 1.0f);                                  // 1 s tick
		void OnGameLoaded();
		void OnDivorced(RE::Actor* a_actor, const std::string& a_name);  // called from Spouses::Divorce
		void OnRemarried(RE::FormID a_ref);                              // called when remarrying someone with an open debt
		void OnCourierNoteReceived();                                    // called when player receives SMMAnnulmentNote
		void OnMessengerGreeted(RE::Actor* a_speaker);                   // called when Temple of Mara messenger greets player
		void OnActorDeath(RE::Actor* a_victim, RE::Actor* a_killer);     // called from DeathSink
		bool PayDebt(RE::FormID a_spouse, bool a_viaMaramal = false);
		void OpenMaramalSettlement();
		void SyncGlobal();
		void ClearAll();                                                 // called from Spouses::ReleaseAll

		// any thread
		[[nodiscard]] bool                     IsBlockedExSpouse(RE::FormID a_ref) const;
		[[nodiscard]] bool                     HasDebtFor(RE::FormID a_ref) const;
		[[nodiscard]] bool                     HasOpenDebt() const;
		[[nodiscard]] std::int32_t             EstimatedPenalty() const;
		[[nodiscard]] std::vector<DivorceDebt> Snapshot() const;

		// serialization ('DIVR', v1 & v2)
		void Save(SKSE::SerializationInterface* a_intfc) const;
		void Load(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version);
		void Revert();

	private:
		void RefreshEstimatedPenalty();
		void ConsumeOneNotice(RE::PlayerCharacter* a_player);
		void ShowAnnulmentPopup(RE::FormID a_spouse);
		void HandlePopupChoice(RE::FormID a_spouse, bool a_hadEnoughGold, std::uint8_t a_choice);
		void HandleMaramalChoice(std::vector<RE::FormID> a_choices, std::uint8_t a_idx);
		void DefaultDebt(DivorceDebt& a_d);
		void RefuseDebt(DivorceDebt& a_d);
		void ApplyExSpouseLockout(RE::FormID a_ref, bool a_notifySff = false);
		void SpawnWildernessThugs(const DivorceDebt& a_d);
		[[nodiscard]] bool IsWildernessSafeForThugs(RE::PlayerCharacter* a_player) const;
		[[nodiscard]] bool IsSettlementOutdoorsSafe(RE::PlayerCharacter* a_player) const;
		enum class SpawnResult : std::int32_t
		{
			kSpawned = 0,
			kDeferred = 1,
			kFailed = 2,
		};

		void MigrateLegacyCourierChest();
		void DeliverNoticeDirect(RE::PlayerCharacter* a_player, DivorceDebt& a_d, const char* a_reason);
		SpawnResult SpawnMessenger(DivorceDebt& a_d);
		void TickMessenger(RE::PlayerCharacter* a_player, float a_dt);
		void CleanupMessenger();

		enum class MessengerPhase : std::int32_t
		{
			kIdle = 0,
			kApproaching = 1,
			kLeaving = 2,
		};

		mutable std::recursive_mutex       lock_;
		std::vector<DivorceDebt>           debts_;
		std::unordered_set<RE::FormID>     blockedExSpouses_;
		std::unordered_set<RE::FormID>     sffBlockedPrev_;
		std::atomic<std::int32_t>          estimatedPenalty_{ 100 };
		float                              pausedAtDay_{ -1.0f };
		int                                sffRemindTicks_{ 0 };
		bool                               popupOpen_{ false };
		RE::FormID                         pendingPopupSpouse_{ 0 };
		MessengerPhase                     messengerPhase_{ MessengerPhase::kIdle };
		RE::FormID                         messengerRef_{ 0 };
		RE::FormID                         leaveMarkerRef_{ 0 };
		RE::FormID                         messengerSpouse_{ 0 };
		float                              messengerElapsed_{ 0.0f };
		float                              messengerCooldown_{ 0.0f };
		float                              messengerReevalAccum_{ 0.0f };
		bool                               messengerLeaveApplied_{ false };
		float                              messengerLeaveRetryAccum_{ 0.0f };
		RE::NiPoint3                       messengerLeaveLastPos_{};
		bool                               messengerLeaveHasPos_{ false };
		std::unordered_map<RE::FormID, int> messengerFailCount_;
	};
}
