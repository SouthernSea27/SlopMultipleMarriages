#include "Config.h"
#include "Forms.h"
#include "Spouses.h"

namespace MM
{
	Settings& Config()
	{
		static Settings s;
		return s;
	}

	std::filesystem::path ConfigPath()
	{
		return std::filesystem::path("Data/SKSE/Plugins/SlopMultipleMarriages.ini");
	}

	namespace
	{
		using KV = std::map<std::string, std::string, std::less<>>;

		std::string Trim(std::string s)
		{
			auto issp = [](unsigned char c) { return std::isspace(c) != 0; };
			while (!s.empty() && issp(s.front())) s.erase(s.begin());
			while (!s.empty() && issp(s.back())) s.pop_back();
			return s;
		}

		KV ReadIni(const std::filesystem::path& a_path)
		{
			KV kv;
			std::ifstream in(a_path);
			std::string line, section;
			while (std::getline(in, line)) {
				line = Trim(line);
				if (line.empty() || line[0] == ';' || line[0] == '#') continue;
				if (line.front() == '[' && line.back() == ']') {
					section = line.substr(1, line.size() - 2);
					continue;
				}
				auto eq = line.find('=');
				if (eq == std::string::npos) continue;
				auto key = Trim(line.substr(0, eq));
				auto val = Trim(line.substr(eq + 1));
				// Inline comments, except for hotkeys: ';' is a valid key name there.
				if (section != "Hotkeys") {
					if (auto sc = val.find(';'); sc != std::string::npos) val = Trim(val.substr(0, sc));
				}
				kv[section + "." + key] = val;
			}
			return kv;
		}

		using Ptr = std::variant<bool*, std::int32_t*, float*, Keys::Hotkey*>;
		struct Entry
		{
			const char* section;
			const char* key;
			Ptr         ptr;
			const char* comment;
		};

		std::vector<Entry> Table(Settings& s)
		{
			return {
				{ "Marriage", "SpouseRelationshipRank", &s.spouseRelationshipRank, "4 = Lover" },
				{ "Marriage", "ProtectSpouses", &s.protectSpouses, nullptr },
				{ "Marriage", "LoversComfort", &s.loversComfort, "Lover's Comfort from any spouse nearby" },
				{ "Marriage", "Notifications", &s.notifications, nullptr },
				{ "Income", "Enabled", &s.income, nullptr },
				{ "Income", "GoldPerDay", &s.incomePerDay, nullptr },
				{ "Income", "MaxDays", &s.incomeMaxDays, "0 = no cap" },
				{ "Income", "OnlyInPlayerHouse", &s.incomeOnlyInPlayerHouse, nullptr },
				{ "Meals", "Enabled", &s.meals, nullptr },
				{ "Meals", "CooldownHours", &s.mealCooldownHours, nullptr },
				{ "Guests", "Enabled", &s.guests, "your friends, your fiance's friends, Dinya Balu and Briehl (like vanilla)" },
				{ "Guests", "FriendsPerSide", &s.guestFriendsPerSide, "0-10, vanilla is 3" },
				{ "Guests", "Spouses", &s.guestSpouses, nullptr },
				{ "Guests", "FollowersAndHousecarls", &s.guestFollowers, nullptr },
				{ "Guests", "FianceFamily", &s.guestFamily, nullptr },
				{ "Guests", "FactionMembers", &s.guestFactions, "members of guilds and factions you belong to" },
				{ "Guests", "FactionMembersEach", &s.guestFactionEach, "0-10 per faction" },
				{ "Guests", "JarlsAndStewards", &s.guestJarls, "of holds where you are thane" },
				{ "Guests", "LimitToSeats", &s.guestLimitToSeats, "only as many guests as the venue has seats (in invitation order)" },
				{ "Guests", "MaxGuests", &s.guestMaxCount, "0 = no cap; when > 0, overrides LimitToSeats and caps total guests across enabled groups (0-46)" },
				{ "Guests", "WaitSeconds", &s.guestWaitSeconds, "wedding day: the ceremony starts when every guest has arrived, or after this many seconds (10-900)" },
				{ "Guests", "FollowerBehavior", &s.weddingFollowerBehavior, "active followers during weddings: 0 = Off, 1 = Sit as guests, 2 = Wait outside / at a distance" },
				{ "Homes", "OnlyOwnedHouses", &s.onlyOwnedHouses, "hide houses whose key you don't carry" },
				{ "Divorce", "RelationshipRank", &s.divorceRelationshipRank, "0 = Acquaintance" },
				{ "Divorce", "KeepMarriageable", &s.divorceKeepMarriageable, nullptr },
				{ "Divorce", "Penalties", &s.divorcePenalties, "optional: courier annulment (half gold), 3-day Maramal grace, wilderness thugs on refusal" },
				{ "Divorce", "ThugIntervalHours", &s.divorceThugIntervalHours, "in-game hours between wilderness thug ambushes (6-336)" },
				{ "MarryAnyone", "Enabled", &s.marryAnyone, nullptr },
				{ "MarryAnyone", "RaiseToFriend", &s.marryAnyoneRaiseToFriend, nullptr },
				{ "Compatibility", "RemoveMaraAmuletFromSpouses", &s.removeMaraAmuletFromSpouses, "for JaySerpa's Amulets of Mara" },
				{ "Compatibility", "HomeLastChoiceWithSFF", &s.homeLastChoiceWithSFF, "last chosen home wins with Slop Follower Framework" },
				{ "Interface", "WindowOpacity", &s.windowOpacity, nullptr },
				{ "Hotkeys", "Menu", &s.menuHotkey, "key name, two keys as 'Left Ctrl + F8', or Unbound" },
				{ "Hotkeys", "MarryAnyone", &s.marryAnyHotkey, "mark the NPC under the crosshair as marriageable" },
			};
		}
	}

	void Settings::Load()
	{
		const auto kv = ReadIni(ConfigPath());
		if (kv.empty()) {
			logger::info("No SlopMultipleMarriages.ini found, using defaults");
			Save();
			return;
		}
		for (auto& e : Table(*this)) {
			auto it = kv.find(std::string(e.section) + "." + e.key);
			if (it == kv.end()) continue;
			const auto& v = it->second;
			try {
				std::visit([&](auto* p) {
					using T = std::remove_pointer_t<decltype(p)>;
					if constexpr (std::is_same_v<T, bool>) *p = (v == "1" || v == "true" || v == "True");
					else if constexpr (std::is_same_v<T, std::int32_t>) *p = std::stoi(v, nullptr, 0);
					else if constexpr (std::is_same_v<T, Keys::Hotkey>) *p = Keys::FromString(v);
					else *p = std::stof(v);
				}, e.ptr);
			} catch (...) {
				logger::warn("Bad value for {}.{}: {}", e.section, e.key, v);
			}
		}
		spouseRelationshipRank = std::clamp(spouseRelationshipRank, 0, 4);
		divorceRelationshipRank = std::clamp(divorceRelationshipRank, -4, 4);
		divorceThugIntervalHours = std::clamp(divorceThugIntervalHours, 6.0f, 336.0f);
		incomePerDay = std::clamp(incomePerDay, 0, 10000);
		incomeMaxDays = std::clamp(incomeMaxDays, 0, 3650);
		mealCooldownHours = std::clamp(mealCooldownHours, 1.0f, 240.0f);
		windowOpacity = std::clamp(windowOpacity, 0.2f, 1.0f);
		guestFriendsPerSide = std::clamp(guestFriendsPerSide, 0, 10);
		guestFactionEach = std::clamp(guestFactionEach, 0, 10);
		guestMaxCount = std::clamp(guestMaxCount, 0, 46);
		guestWaitSeconds = std::clamp(guestWaitSeconds, 10, 900);
		weddingFollowerBehavior = std::clamp(weddingFollowerBehavior, 0, 2);
		logger::info("SlopMultipleMarriages.ini loaded");
	}

	void Settings::Save() const
	{
		std::error_code ec;
		std::filesystem::create_directories(ConfigPath().parent_path(), ec);
		std::ofstream o(ConfigPath(), std::ios::trunc);
		if (!o) {
			logger::error("Could not write {}", ConfigPath().string());
			return;
		}
		o << "; Slop Multiple Marriages settings. Edited in-game via SKSE Menu Framework.\n";
		std::string section;
		for (auto& e : Table(const_cast<Settings&>(*this))) {
			if (section != e.section) {
				section = e.section;
				o << "\n[" << section << "]\n";
			}
			if (e.comment) o << "; " << e.comment << "\n";
			o << e.key << "=";
			std::visit([&](auto* p) {
				using T = std::remove_pointer_t<decltype(p)>;
				if constexpr (std::is_same_v<T, bool>) o << (*p ? "1" : "0");
				else if constexpr (std::is_same_v<T, Keys::Hotkey>) o << Keys::ToString(*p);
				else o << *p;
			}, e.ptr);
			o << "\n";
		}
	}

	void Settings::ApplyToGame() const
	{
		if (auto* g = Forms::Get().enabled) g->value = 1.0f;
	}
}
