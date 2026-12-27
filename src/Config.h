#pragma once

#include "Keys.h"

namespace MM
{
	struct Settings
	{
		// Marriage
		std::int32_t spouseRelationshipRank{ 4 };    // 4 = Lover
		bool         protectSpouses{ true };
		bool         loversComfort{ true };          // Lover's Comfort from any spouse nearby when you sleep
		bool         notifications{ true };

		// Income & meals
		bool         income{ true };
		std::int32_t incomePerDay{ 100 };
		std::int32_t incomeMaxDays{ 30 };            // 0 = no cap
		bool         incomeOnlyInPlayerHouse{ false };
		bool         meals{ true };
		float        mealCooldownHours{ 24.0f };

		// Wedding guests
		bool         guests{ true };                 // vanilla-style: friends of both of you, Dinya Balu and Briehl
		std::int32_t guestFriendsPerSide{ 3 };
		bool         guestSpouses{ false };
		bool         guestFollowers{ false };        // current followers (SFF too) and your housecarls
		bool         guestFamily{ false };           // your fiancé's relatives
		bool         guestFactions{ false };         // members of the guilds and factions you belong to
		std::int32_t guestFactionEach{ 3 };
		bool         guestJarls{ false };            // jarls and stewards of holds where you are thane
		bool         guestLimitToSeats{ true };      // invite only as many as the venue has seats
		std::int32_t guestMaxCount{ 0 };             // 0 = no cap; when > 0, overrides all other guest count limits (including LimitToSeats)
		std::int32_t guestWaitSeconds{ 120 };        // on the wedding day: start when all guests are there, or after this wait
		std::int32_t weddingFollowerBehavior{ 1 };   // 0 = Off (don't interfere), 1 = Sit as guests, 2 = Wait outside / at a distance

		// Homes
		bool         onlyOwnedHouses{ false };       // hide player houses whose key you don't carry (Hearthfire always shown)

		// Divorce
		std::int32_t divorceRelationshipRank{ 0 };   // 0 = Acquaintance
		bool         divorceKeepMarriageable{ true };
		bool         divorcePenalties{ false };      // optional: courier annulment (half gold), Maramal proxy, wilderness thugs
		float        divorceThugIntervalHours{ 48.0f }; // in-game hours between wilderness thug ambushes (6-336)

		// Marry anyone
		bool         marryAnyone{ true };
		bool         marryAnyoneRaiseToFriend{ true };  // relationship rank at least 1 so courtship can start

		// Compatibility
		bool         removeMaraAmuletFromSpouses{ true };  // JaySerpa's amulet-wearing NPCs: spouses stop "looking"
		bool         homeLastChoiceWithSFF{ true };        // last chosen home wins with Slop Follower Framework

		// Interface
		float        windowOpacity{ 1.0f };

		// Hotkeys
		Keys::Hotkey menuHotkey{ 0x42, 0 };     // F8
		Keys::Hotkey marryAnyHotkey{ 0, 0 };    // mark NPC under crosshair as marriageable

		void Load();
		void Save() const;
		void ApplyToGame() const;
	};

	Settings&             Config();
	std::filesystem::path ConfigPath();
}
