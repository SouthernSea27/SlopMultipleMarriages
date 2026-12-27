#pragma once

namespace MM
{
	struct DivorceDebt
	{
		enum class State : std::int32_t
		{
			kPendingCourier = 0,  // waiting ~1 in-game day before WICourier delivers annulment notice
			kCourierSent = 1,     // WICourier queued; waiting for player to receive the notice
			kGracePeriod = 2,     // player chose "Pay Maramal within 3 days"
			kDefaulted = 3,       // refused or 3-day deadline expired -> thugs spawn periodically, ex barred
		};

		RE::FormID   spouse{ 0 };
		std::string  name;
		State        state{ State::kPendingCourier };
		std::int32_t amount{ 0 };
		float        triggerDay{ 0.0f };    // GameDaysPassed() when courier should be dispatched
		float        deadlineDay{ 0.0f };   // GameDaysPassed() when 3-day Maramal grace expires
		float        nextThugDay{ 0.0f };   // GameDaysPassed() for next wilderness thug ambush
	};

	class Divorce
	{
	public:
		static Divorce& Get();

		// game thread
		void Update();                                                   // 1 s tick
		void OnGameLoaded();
		void OnDivorced(RE::Actor* a_actor, const std::string& a_name);  // called from Spouses::Divorce
		void OnCourierNoteReceived();                                    // called when player receives SMMAnnulmentNote
		void OnActorDeath(RE::Actor* a_victim, RE::Actor* a_killer);     // called from DeathSink
		bool PayDebt(RE::FormID a_spouse, bool a_viaMaramal = false);
		void PayOldestViaMaramal();

		// any thread
		[[nodiscard]] bool                     IsBlockedExSpouse(RE::FormID a_ref) const;
		[[nodiscard]] bool                     HasDebtFor(RE::FormID a_ref) const;
		[[nodiscard]] std::vector<DivorceDebt> Snapshot() const;

		// serialization ('DIVR', v1)
		void Save(SKSE::SerializationInterface* a_intfc) const;
		void Load(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version);
		void Revert();

	private:
		void SyncGlobal();
		void ShowAnnulmentPopup(RE::FormID a_spouse);
		void HandlePopupChoice(RE::FormID a_spouse, bool a_hadEnoughGold, std::uint8_t a_choice);
		void DefaultDebt(DivorceDebt& a_d);
		void ApplyExSpouseLockout(RE::FormID a_ref);
		void SpawnWildernessThugs(const DivorceDebt& a_d);
		[[nodiscard]] bool IsWildernessSafeForThugs(RE::PlayerCharacter* a_player) const;

		mutable std::recursive_mutex       lock_;
		std::vector<DivorceDebt>           debts_;
		std::unordered_set<RE::FormID>     blockedExSpouses_;
		bool                               popupOpen_{ false };
	};
}
