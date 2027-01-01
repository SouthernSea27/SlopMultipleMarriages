#pragma once

#include "Config.h"
#include "Forms.h"

namespace MM
{
	void  Notify(const std::string& a_msg);
	float GameDaysPassed();

	struct Spouse
	{
		RE::FormID   refID{ 0 };
		std::string  name;
		Forms::Home  home{ Forms::Home::kOwnHome };
		float        marriedDay{ 0.0f };
		float        lastMealDay{ -100.0f };
		float        incomeFromDay{ 0.0f };
		bool         wasProtected{ false };
		bool         wasPotential{ false };     // already a marriage candidate before the wedding
		bool         sffLeftover{ false };      // SFF dismissed them; its custom home may override the marriage home
		float        homeChosenAt{ -1.0f };     // GameDaysPassed() when marriage home was last explicitly chosen in SMM
		float        sffRecruitedAt{ -1.0f };   // GameDaysPassed() when SMM last saw them enter SFF's roster
		bool         homeFromSFF{ false };      // SFF's custom home currently wins
		std::int32_t arrangementGold{ -1 };     // player gold locked when wedding was arranged (-1 = unset)

		// runtime, refreshed each tick (not saved)
		bool         loaded{ false };
		float        distance{ 0.0f };
		std::string  location;
		bool         sffManaged{ false };       // currently a Slop Follower Framework follower
		bool         vanillaSpouse{ false };    // held by the vanilla marriage quest (RelationshipMarriageFIN)
		bool         newlywed{ false };
		bool         sffHomeCheckPending{ false };
		bool         sffCheckLoopActive{ false };
		int          sffLoadedRetries{ 0 };

		[[nodiscard]] RE::Actor*   Actor() const;
		[[nodiscard]] std::int32_t PendingIncome() const;
		[[nodiscard]] bool         MealReady() const;
		[[nodiscard]] float        HoursUntilMeal() const;
	};

	class Spouses
	{
	public:
		static Spouses& Get();

		// game thread
		void Update();                                   // 1 s tick
		void ReapplyAll();                               // after load
		void LogDiagnostics();
		void OnDeath(RE::Actor* a_actor);
		void OnSleepStop();
		void OnSpouseTopic(RE::Actor* a_speaker, std::string_view a_topicKey);   // vanilla-linked spouse lines

		Spouse& Marry(RE::Actor* a_actor, bool a_deferHome = false, std::int32_t a_arrangementGold = -1);  // after the ceremony
		bool Divorce(RE::FormID a_ref);
		void SetHome(RE::FormID a_ref, Forms::Home a_home);
		void ApplyHomeFor(RE::FormID a_ref);
		void SendToMarriageHome(RE::FormID a_ref);       // clears SFF's leftover home package
		bool Summon(RE::FormID a_ref);
		bool TeleportTo(RE::FormID a_ref);
		bool HandToVanilla(RE::FormID a_ref);            // before uninstalling: vanilla quest takes this spouse
		bool MakeMarriageable(RE::Actor* a_actor, bool a_notify = true);
		void MakeMarriageableByID(RE::FormID a_ref);
		void RemoveMarriageable(RE::FormID a_ref);
		void MarkCrosshairTarget();
		bool HouseAvailable(Forms::Home a_home) const;

		// Start over: find every spouse/fiance, mark missed ones by hand, release them all.
		void MarkAsSpouse(RE::FormID a_ref);
		void PrepareRelease();                           // fills the confirm list (game thread)
		void ReleaseAll();                               // no relationship penalty
		void CancelRelease();
		[[nodiscard]] std::optional<std::vector<std::string>> PendingRelease() const;

		// any thread
		[[nodiscard]] std::size_t              Count() const;
		[[nodiscard]] bool                     IsSpouse(RE::FormID a_ref) const;
		[[nodiscard]] std::vector<Spouse>      Snapshot() const;
		[[nodiscard]] std::vector<std::pair<RE::FormID, std::string>> MarriageableSnapshot() const;

		// serialization
		void Save(SKSE::SerializationInterface* a_intfc) const;
		void Load(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version);
		void Revert();

	private:
		Spouse* Find(RE::FormID a_ref);
		Spouse& Register(RE::Actor* a_actor, bool a_apply = true, std::int32_t a_arrangementGold = -1);
		void    Apply(Spouse& a_s, bool a_newlyMarried, bool a_applyHome = true);
		void    ApplyHome(Spouse& a_s);
		void    ClearHome(RE::Actor* a_actor, RE::TESPackage* a_keep1 = nullptr, RE::TESPackage* a_keep2 = nullptr);
		void    ClearSffSandboxIfUnmanaged(RE::Actor* a_actor);
		void    ResolveSffHomeDecision(Spouse& a_s, RE::Actor* a_actor);
		void    ScheduleSffHomeCheck(RE::FormID a_ref, int a_triesLeft);
		void    RunSffHomeCheck(RE::FormID a_ref, int a_triesLeft);
		void    RefreshHouseAvailability();
		void    TickSpouse(Spouse& a_s, RE::Actor* a_actor);
		void    ImportVanillaSpouse();
		std::vector<RE::Actor*> DetectAll();
		void    ReleaseActor(RE::Actor* a_actor, const Spouse* a_entry);
		void    ScanMarriedFaction();
		void    EnsureCandidate(RE::Actor* a_actor, bool a_full);
		void    ReapplyCandidates(bool a_full);
		Forms::Home DetectHome(RE::Actor* a_actor) const;

		mutable std::recursive_mutex                    lock_;
		std::vector<Spouse>                             list_;
		std::map<RE::FormID, std::string>               marriageable_;  // NPCs this mod made marriage candidates
		std::optional<std::vector<std::string>>         pendingRelease_;
		std::array<bool, static_cast<std::size_t>(Forms::Home::kTotal)> houseAvail_{};
	};

	// shared helpers (Spouses.cpp)
	namespace Util
	{
		bool         IsInGame();
		void         SetInGame(bool a_v);
		std::uint64_t LoadGeneration();
		void         BumpLoadGeneration();
		void         Task(std::function<void()> a_fn);
		void         Later(std::chrono::milliseconds a_delay, std::function<void()> a_fn);
		RE::NiPoint3 SnapToGround(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_origin, const RE::NiPoint3& a_target);
		bool         MoveActorNearPlayer(RE::Actor* a_actor);
		bool        Running(const RE::TESQuest* a_quest);
		void        StartQuest(RE::TESQuest* a_quest);
		void        StopAndReset(RE::TESQuest* a_quest);
		RE::BGSRefAlias* FindRefAlias(RE::TESQuest* a_quest, std::string_view a_name);
		RE::Actor*  FinSpouse(RE::TESQuest* a_fin);
		std::int32_t FactionRank(RE::Actor* a_actor, RE::TESFaction* a_faction);
		void        SetRank(RE::Actor* a_actor, RE::TESFaction* a_faction, std::int8_t a_rank);
		std::int32_t ItemCount(RE::TESObjectREFR* a_ref, RE::TESBoundObject* a_obj);
		void        SetRelationshipRank(RE::Actor* a_actor, std::int32_t a_rank);
		void        DumpQuest(RE::TESQuest* a_quest, const char* a_label);
		std::string RefLabel(RE::TESObjectREFR* a_ref);
		RE::Actor*  CrosshairActor();
		bool        PlayerBusy();
		void        WriteString(SKSE::SerializationInterface* a_intfc, const std::string& a_s);
		std::string ReadString(SKSE::SerializationInterface* a_intfc);
	}
}
