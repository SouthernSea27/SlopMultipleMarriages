#pragma once

// Wedding guests: who is invited (vanilla-style plus the optional expanded groups), seating and clean-up.
namespace MM::Guests
{
	struct Guest
	{
		RE::FormID  ref{ 0 };
		std::string name;
		std::string why;        // shown in the window
		bool        loverSide{ false };
	};

	struct SeatSpot
	{
		RE::FormID furniture{ 0 };
		RE::NiPoint3 pos{};
		float      heading{ 0.0f };
	};

	// game thread (the temple must be loaded)
	std::vector<Guest>    Pick(RE::Actor* a_lover);
	std::vector<SeatSpot> FindSeats();                                     // free sitting spots in the temple
	std::vector<SeatSpot> FindSeatsNear(RE::TESObjectREFR* a_center, float a_radius);
	// Sitting spots within a_radius of a_center; nullopt when the venue's cell isn't loaded (seats unknown).
	std::optional<std::size_t> CountSeatsNear(RE::TESObjectREFR* a_center, float a_radius);
	// Free sitting spots within a_radius of either side marker (excluding chairs behind walls and seats occupied by non-guests unless a_ignoreOccupied).
	std::optional<std::vector<SeatSpot>> FindReachableFreeSeats(RE::TESObjectREFR* a_sideA, RE::TESObjectREFR* a_sideB, float a_radius,
		const std::vector<RE::FormID>& a_guests = {}, bool a_ignoreOccupied = false);
	// Count of reachable free sitting spots; nullopt when the venue's cell isn't loaded.
	std::optional<std::size_t> CountReachableFreeSeats(RE::TESObjectREFR* a_sideA, RE::TESObjectREFR* a_sideB, float a_radius,
		const std::vector<RE::FormID>& a_guests, bool a_ignoreOccupied = false);
}
