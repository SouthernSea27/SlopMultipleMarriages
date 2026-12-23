#include "UI.h"
#include "Compat.h"
#include "Config.h"
#include "Courtship.h"
#include "Forms.h"
#include "Spouses.h"

// Pulls in <windows.h>; must come after CommonLib (PCH.h is force-included).
#include <cfloat>
#include "SKSEMenuFramework.h"

namespace MM::Compat
{
	bool HasMenuFramework() { return SKSEMenuFramework::IsInstalled(); }
}

namespace MM::UI
{
	using namespace ImGuiMCP;
	using Home = Forms::Home;

	namespace
	{
		MENU_WINDOW             g_window = nullptr;
		std::atomic<RE::FormID> g_selected{ 0 };
		std::atomic<RE::FormID> g_confirmDivorce{ 0 };

		constexpr ImVec4 kGreen{ 0.45f, 0.85f, 0.45f, 1.0f };
		constexpr ImVec4 kYellow{ 0.95f, 0.80f, 0.35f, 1.0f };
		constexpr ImVec4 kRed{ 0.95f, 0.40f, 0.40f, 1.0f };
		constexpr ImVec4 kGrey{ 0.60f, 0.60f, 0.60f, 1.0f };
		constexpr ImVec4 kBlue{ 0.50f, 0.70f, 1.00f, 1.0f };
		constexpr ImVec4 kPink{ 0.95f, 0.60f, 0.75f, 1.0f };

		void Task(std::function<void()> a_fn) { SKSE::GetTaskInterface()->AddTask(std::move(a_fn)); }

		void SettingsChanged()
		{
			Config().Save();
			Task([]() { Config().ApplyToGame(); });
		}

		void HelpMarker(const char* a_text)
		{
			ImGuiMCP::SameLine();
			ImGuiMCP::TextDisabled("(?)");
			if (ImGuiMCP::IsItemHovered(0)) ImGuiMCP::SetTooltip("%s", a_text);
		}

		void Check(const char* a_label, bool* a_v, const char* a_help = nullptr)
		{
			const bool c = ImGuiMCP::Checkbox(a_label, a_v);
			if (a_help) HelpMarker(a_help);
			if (c) SettingsChanged();
		}

		// ---- hotkey capture (polls the keyboard; the menu swallows game input) ----
		struct Binder
		{
			Keys::Hotkey*              target{ nullptr };
			std::vector<std::uint32_t> order;
			std::vector<std::uint32_t> current;
			bool                       sawDown{ false };
			int                        settle{ 0 };
		};
		Binder g_bind;

		std::uint32_t VkToDx(int a_vk)
		{
			switch (a_vk) {
			case VK_PAUSE:    return 0xC5;
			case VK_NUMLOCK:  return 0x45;
			case VK_SNAPSHOT: return 0xB7;
			default: break;
			}
			const UINT sc = MapVirtualKeyW(static_cast<UINT>(a_vk), MAPVK_VK_TO_VSC_EX);
			if (!sc) return 0;
			const bool extended = (sc & 0xFF00) == 0xE000 || (sc & 0xFF00) == 0xE100;
			const std::uint32_t code = (sc & 0xFF) | (extended ? 0x80u : 0u);
			return code < 256 ? code : 0;
		}

		void PollBinder()
		{
			if (!g_bind.target) return;
			if (g_bind.settle > 0) {
				--g_bind.settle;
				return;
			}
			g_bind.current.clear();
			for (int vk = 0x08; vk <= 0xFE; ++vk) {
				if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) continue;
				if ((GetAsyncKeyState(vk) & 0x8000) == 0) continue;
				if (const auto code = VkToDx(vk); code && std::ranges::find(g_bind.current, code) == g_bind.current.end()) {
					g_bind.current.push_back(code);
				}
			}
			for (auto code : g_bind.current) {
				if (g_bind.order.size() < 2 && std::ranges::find(g_bind.order, code) == g_bind.order.end()) {
					g_bind.order.push_back(code);
				}
			}
			if (!g_bind.current.empty()) {
				g_bind.sawDown = true;
				return;
			}
			if (!g_bind.sawDown) return;
			if (!(g_bind.order.size() == 1 && g_bind.order[0] == 0x01)) {  // Esc alone cancels
				if (g_bind.order.size() == 1) {
					*g_bind.target = { g_bind.order[0], 0 };
				} else if (g_bind.order.size() == 2) {
					*g_bind.target = { g_bind.order[1], g_bind.order[0] };
				}
				Config().Save();
			}
			g_bind = {};
		}

		void KeyBind(const char* a_label, Keys::Hotkey* a_hk)
		{
			ImGuiMCP::PushID(a_label);
			ImGuiMCP::Text("%s:", a_label);
			ImGuiMCP::SameLine(260.0f, -1.0f);
			if (g_bind.target == a_hk) {
				std::string sofar;
				for (auto c : g_bind.order) sofar += (sofar.empty() ? "" : " + ") + Keys::CodeName(c);
				ImGuiMCP::TextColored(kYellow, "%s", sofar.empty() ? "Press a key or two keys together (Esc cancels)..." : (sofar + "  (release to confirm)").c_str());
			} else {
				ImGuiMCP::TextColored(kBlue, "%s", Keys::ToString(*a_hk).c_str());
				ImGuiMCP::SameLine(460.0f, -1.0f);
				ImGuiMCP::BeginDisabled(g_bind.target != nullptr);
				if (ImGuiMCP::Button("Bind")) {
					g_bind = {};
					g_bind.target = a_hk;
					g_bind.settle = 2;
				}
				ImGuiMCP::SameLine();
				if (ImGuiMCP::Button("Clear")) {
					*a_hk = {};
					Config().Save();
				}
				ImGuiMCP::EndDisabled();
			}
			ImGuiMCP::PopID();
		}

		// ---- Spouses tab --------------------------------------------------
		void DrawSpouseDetail(const Spouse& s)
		{
			const auto ref = s.refID;
			const auto& c = Config();

			ImGuiMCP::TextColored(kPink, "%s", s.name.c_str());
			if (s.vanillaSpouse) {
				ImGuiMCP::SameLine();
				ImGuiMCP::TextColored(kBlue, "(vanilla spouse)");
				HelpMarker("This spouse is held by the vanilla marriage quest (RelationshipMarriageFIN).");
			}
			if (ImGuiMCP::Button("Summon")) Task([ref]() { Spouses::Get().Summon(ref); });
			ImGuiMCP::SameLine();
			if (ImGuiMCP::Button("Teleport to")) {
				Close();
				Task([ref]() { Spouses::Get().TeleportTo(ref); });
			}
			if (s.newlywed) {
				ImGuiMCP::TextColored(kYellow, "Just married: talk to them to choose where you'll live.");
			}
			if (s.sffManaged) {
				ImGuiMCP::TextColored(kBlue, "Following you (Slop Follower Framework)");
				HelpMarker("While they follow you, SFF decides their protection and where they go. Their marriage home applies again once dismissed.");
			} else if (!c.homeLastChoiceWithSFF && s.sffLeftover) {
				ImGuiMCP::TextColored(kYellow, "Dismissed by Slop Follower Framework");
				HelpMarker("If SFF has a custom home set for them, it keeps them there instead of their marriage home. "
				           "'Send to marriage home' removes SFF's leftover and applies the home below.");
				if (ImGuiMCP::Button("Send to marriage home")) Task([ref]() { Spouses::Get().SendToMarriageHome(ref); });
			}
			if (s.loaded) {
				ImGuiMCP::TextDisabled("Nearby, %.0f units away", s.distance);
			} else {
				ImGuiMCP::TextDisabled("%s", s.location.empty() ? "Elsewhere" : s.location.c_str());
			}
			const auto days = static_cast<int>(GameDaysPassed() - s.marriedDay);
			ImGuiMCP::TextDisabled("Married %d day%s ago", days, days == 1 ? "" : "s");
			ImGuiMCP::Separator();

			ImGuiMCP::SeparatorText("Home");
			std::vector<Home> options;
			if (s.vanillaSpouse || s.home == Home::kVanilla) options.push_back(Home::kVanilla);
			for (std::int32_t i = 0; i < static_cast<std::int32_t>(Home::kTotal); ++i) {
				const auto h = static_cast<Home>(i);
				if (Spouses::Get().HouseAvailable(h) || h == s.home) options.push_back(h);
			}
			const bool showSffHome = Forms::Get().sffManaged != nullptr && c.homeLastChoiceWithSFF && s.homeFromSFF;
			std::vector<const char*> labels;
			int current = 0;
			for (std::size_t i = 0; i < options.size(); ++i) {
				labels.push_back(options[i] == Home::kVanilla ? "Vanilla (the vanilla marriage quest decides)" : Forms::HomeName(options[i]));
				if (!showSffHome && options[i] == s.home) current = static_cast<int>(i);
			}
			int sffHomeIndex = -1;
			if (showSffHome) {
				sffHomeIndex = static_cast<int>(labels.size());
				labels.push_back("Slop Follower Framework home");
				current = sffHomeIndex;
			}
			ImGuiMCP::SetNextItemWidth(320.0f);
			if (ImGuiMCP::Combo("Lives at", &current, labels.data(), static_cast<int>(labels.size()), -1)) {
				if (current != sffHomeIndex) {
					const auto h = options[static_cast<std::size_t>(current)];
					Task([ref, h]() { Spouses::Get().SetHome(ref, h); });
				}
			}
			HelpMarker("Player houses use the vanilla spouse AI packages for that house (needs PapyrusUtil).\n"
			           "'Their own home' gives them back their normal daily life.\n"
			           "'Stay where they are now' works for any house, including Severin Manor and modded homes.");

			if (!s.vanillaSpouse) {
				ImGuiMCP::SeparatorText("Life together");
				if (c.income) {
					const auto gold = s.PendingIncome();
					if (gold > 0) ImGuiMCP::TextColored(kGreen, "Store earnings waiting: %d gold", gold);
					else ImGuiMCP::TextDisabled("No store earnings yet (%d gold per day)", c.incomePerDay);
				}
				if (c.meals) {
					if (s.MealReady()) ImGuiMCP::TextColored(kGreen, "A home-cooked meal is ready");
					else ImGuiMCP::TextDisabled("Next meal in %.0f hours", s.HoursUntilMeal());
				}
				ImGuiMCP::TextDisabled("Ask them in person to collect earnings or a meal.");
			}

			ImGuiMCP::SeparatorText("Divorce");
			if (g_confirmDivorce != ref) {
				if (ImGuiMCP::Button("Divorce...")) g_confirmDivorce = ref;
			} else {
				ImGuiMCP::TextColored(kRed, "End your marriage with %s?", s.name.c_str());
				if (ImGuiMCP::Button("Yes, divorce")) {
					Task([ref]() { Spouses::Get().Divorce(ref); });
					g_confirmDivorce = 0;
				}
				ImGuiMCP::SameLine();
				if (ImGuiMCP::Button("Cancel")) g_confirmDivorce = 0;
			}
		}

		void DrawSpouses()
		{
			const auto list = Spouses::Get().Snapshot();
			if (list.empty()) {
				ImGuiMCP::TextWrapped("You're not married yet. Wear an Amulet of Mara, court someone, and have Maramal hold the ceremony "
				                      "at the Temple of Mara in Riften. You can marry as many people as you like.");
				return;
			}
			auto sel = g_selected.load();
			if (std::ranges::none_of(list, [sel](const Spouse& s) { return s.refID == sel; })) {
				sel = list.front().refID;
				g_selected = sel;
			}
			ImGuiMCP::BeginChild("##list", ImVec2{ 360.0f, 0.0f }, ImGuiChildFlags_Border, 0);
			if (ImGuiMCP::BeginTable("##spousetable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit, ImVec2{ 0, 0 }, 0.0f)) {
				ImGuiMCP::TableSetupColumn("Spouse", ImGuiTableColumnFlags_WidthStretch, 0.0f, 0);
				ImGuiMCP::TableSetupColumn("##summon", ImGuiTableColumnFlags_WidthFixed, 64.0f, 0);
				ImGuiMCP::TableSetupColumn("##goto", ImGuiTableColumnFlags_WidthFixed, 54.0f, 0);
				for (auto& s : list) {
					ImGuiMCP::TableNextRow(0, 0.0f);
					ImGuiMCP::PushID(static_cast<int>(s.refID));
					ImGuiMCP::TableNextColumn();
					auto label = s.vanillaSpouse ? s.name + "  *" : s.name;
					if ((!Config().homeLastChoiceWithSFF && s.sffLeftover) || s.newlywed) label += "  !";
					if (ImGuiMCP::Selectable(label.c_str(), s.refID == sel, 0, ImVec2{ 0, 0 })) {
						g_selected = s.refID;
						g_confirmDivorce = 0;
					}
					const auto id = s.refID;
					ImGuiMCP::TableNextColumn();
					if (ImGuiMCP::SmallButton("Summon")) Task([id]() { Spouses::Get().Summon(id); });
					if (ImGuiMCP::IsItemHovered(0)) ImGuiMCP::SetTooltip("Summon %s to you", s.name.c_str());
					ImGuiMCP::TableNextColumn();
					if (ImGuiMCP::SmallButton("Go to")) {
						Close();
						Task([id]() { Spouses::Get().TeleportTo(id); });
					}
					if (ImGuiMCP::IsItemHovered(0)) ImGuiMCP::SetTooltip("Teleport to %s", s.name.c_str());
					ImGuiMCP::PopID();
				}
				ImGuiMCP::EndTable();
			}
			ImGuiMCP::Separator();
			ImGuiMCP::TextDisabled("%zu spouse%s", list.size(), list.size() == 1 ? "" : "s");
			ImGuiMCP::TextDisabled("* vanilla  ! needs attention");
			ImGuiMCP::EndChild();
			ImGuiMCP::SameLine();
			ImGuiMCP::BeginChild("##detail", ImVec2{ 0.0f, 0.0f }, ImGuiChildFlags_Border, 0);
			for (auto& s : list) {
				if (s.refID == sel) DrawSpouseDetail(s);
			}
			ImGuiMCP::EndChild();
		}

		// ---- Courtship tab ------------------------------------------------
		void DrawCourtship()
		{
			const auto st = Courtship::Get().Status();
			using S = Courtship::Stage;
			const auto stage = static_cast<S>(st.stage);

			ImGuiMCP::SeparatorText("Marrying again");
			if (!st.vanillaUsed && st.vanillaAvailable) {
				ImGuiMCP::TextColored(kGreen, "Your next marriage is the normal vanilla one (Amulet of Mara, Maramal, the Temple of Mara).");
			} else if (!st.vanillaUsed && !st.vanillaAvailable && st.spouseCount == 0 && st.fiance.empty()) {
				ImGuiMCP::TextColored(kYellow, "The vanilla courtship quest isn't running in this save, so this mod handles your first marriage too (no donation). "
				                               "Wear an Amulet of Mara and talk to a marriage candidate.");
			} else if (st.vanillaEngaged) {
				ImGuiMCP::TextColored(kYellow, "You're engaged the vanilla way: finish that wedding first.");
			} else if (!st.fiance.empty()) {
				// engaged through this mod, see below
			} else if (st.permission) {
				ImGuiMCP::TextColored(kGreen, "Maramal gave his blessing: wear an Amulet of Mara and propose to someone.");
			} else {
				ImGuiMCP::TextWrapped("To marry again, ask Maramal at the Temple of Mara in Riften and donate %d gold (1000 for each spouse you have).", st.price);
				if (!st.canRemarry && st.spouseCount == 0) ImGuiMCP::TextDisabled("No spouse found yet.");
			}

			if (!st.fiance.empty()) {
				ImGuiMCP::SeparatorText("Wedding planner");
				ImGuiMCP::TextColored(kPink, "Engaged to %s", st.fiance.c_str());
				if (stage == S::kEngaged) {
					int v = st.plannedVenue;
					std::vector<const char*> names;
					for (auto& n : st.venues) names.push_back(n.c_str());
					ImGuiMCP::SetNextItemWidth(320.0f);
					if (ImGuiMCP::Combo("Venue", &v, names.data(), static_cast<int>(names.size()), -1)) {
						Task([v]() { Courtship::Get().SetPlannedVenue(v); });
					}
					HelpMarker("Add venues with the Mark Wedding Venue power: stand where the couple should stand, facing where the altar should be, "
					           "somewhere without hostiles nearby.");
					if (v > 0) {
						ImGuiMCP::SameLine();
						if (ImGuiMCP::Button("Remove venue")) Task([v]() { Courtship::Get().ForgetVenue(v); });
					}
					ImGuiMCP::Text("Officiant: %s", st.officiant.c_str());
					ImGuiMCP::SameLine();
					if (ImGuiMCP::Button("Use NPC under crosshair")) Task([]() { Courtship::Get().SetOfficiantFromCrosshair(); });
					if (st.officiantIsCustom) {
						ImGuiMCP::SameLine();
						if (ImGuiMCP::Button("Back to Maramal")) Task([]() { Courtship::Get().SetOfficiantMaramal(); });
					}
					HelpMarker("The vanilla ceremony lines are voiced for Maramal's voice. Another officiant says them with their voice where the game has it, "
					           "otherwise as silent subtitles.");
					ImGuiMCP::TextDisabled("Guests are chosen from the guest settings (Settings tab).");
					if (ImGuiMCP::Button("Arrange the wedding")) Task([]() { Courtship::Get().Arrange(); });
					HelpMarker("Same as asking Maramal. The wedding is held from tomorrow; the guests set off now and walk there.");
				} else {
					ImGuiMCP::Text("Venue: %s   Officiant: %s", st.venue.c_str(), st.officiant.c_str());
					if (stage == S::kArranged) {
						const float wait = st.ceremonyDay - GameDaysPassed();
						if (wait > 0.0f) ImGuiMCP::TextDisabled("The wedding is in %.0f hours or later. Go to the venue then.", wait * 24.0f);
						else ImGuiMCP::TextColored(kYellow, "Today: go to the venue.");
					} else if (stage == S::kGathering) {
						const int left = std::max(0, Config().guestWaitSeconds - static_cast<int>(st.waited));
						ImGuiMCP::TextColored(kYellow, "Guests arriving: %d of %zu. The ceremony starts when all are here, or in about %d s.", st.guestsArrived,
							st.guests.size(), left);
					} else if (stage == S::kCeremony) {
						ImGuiMCP::TextColored(kYellow, "The ceremony is under way.");
					}
				}
				if (!st.guests.empty() && ImGuiMCP::TreeNode(fmt::format("Guests ({})", st.guests.size()).c_str())) {
					for (auto& [name, why] : st.guests) ImGuiMCP::BulletText("%s - %s", name.c_str(), why.c_str());
					ImGuiMCP::TreePop();
				}
				if (ImGuiMCP::Button("Call off the engagement")) Task([]() { Courtship::Get().ClearEngagement(true); });
			} else if (stage == S::kReception) {
				ImGuiMCP::SeparatorText("Wedding reception");
				ImGuiMCP::TextColored(kGreen, "Reception at %s", st.venue.c_str());
				ImGuiMCP::TextWrapped("Talk to %s to choose where you'll live, or speak with your guests. Leave the venue or end the reception when ready.",
					st.receptionSpouse.empty() ? "your spouse" : st.receptionSpouse.c_str());
				if (ImGuiMCP::Button("End reception")) Task([]() { Courtship::Get().EndReception(); });
			}
			ImGuiMCP::Spacing();
			if (ImGuiMCP::Button("Add Amulet of Mara")) Task([]() { Courtship::Get().AddAmulet(); });
			HelpMarker("Puts one vanilla Amulet of Mara in your inventory.");
			ImGuiMCP::SameLine();
			if (ImGuiMCP::Button("Summon Maramal")) Task([]() { Courtship::Get().SummonMaramal(); });
			HelpMarker("Summons Maramal in front of you.");
			if (!st.maramalFound) ImGuiMCP::TextColored(kRed, "Maramal not found: permission to marry again needs him.");

			ImGuiMCP::SeparatorText("Start over");
			if (ImGuiMCP::Button("Mark NPC under crosshair as spouse")) {
				Task([]() { Spouses::Get().MarkCrosshairAsSpouse(); });
			}
			HelpMarker("For a spouse the mod didn't detect (for example after a marriage made by another mod or a broken save). "
			           "Look at them, open this window and press the button.");
			const auto pending = Spouses::Get().PendingRelease();
			if (!pending) {
				if (ImGuiMCP::Button("Release all spouses and engagements...")) {
					Task([]() { Spouses::Get().PrepareRelease(); });
				}
				HelpMarker("Ends every marriage and engagement the game knows about, without a relationship penalty, "
				           "keeps them marriageable, and resets the vanilla marriage quests so you can start fresh.");
			} else {
				if (pending->empty()) {
					ImGuiMCP::TextColored(kYellow, "No spouses or engagements found. Releasing only resets the vanilla marriage quests.");
				} else {
					ImGuiMCP::TextColored(kRed, "Release these %zu? Relationship ranks stay as they are.", pending->size());
					for (auto& n : *pending) ImGuiMCP::BulletText("%s", n.c_str());
				}
				if (ImGuiMCP::Button("Yes, release all")) {
					Task([]() { Spouses::Get().ReleaseAll(); });
				}
				ImGuiMCP::SameLine();
				if (ImGuiMCP::Button("Cancel")) {
					Task([]() { Spouses::Get().CancelRelease(); });
				}
			}

			ImGuiMCP::SeparatorText("Vanilla marriage");
			{
				ImGuiMCP::TextDisabled("Vanilla spouse: %s", st.finSpouse.empty() ? "none" : st.finSpouse.c_str());
				static bool confirmReset = false;
				if (!confirmReset) {
					if (ImGuiMCP::Button("Reset the vanilla marriage...")) confirmReset = true;
					HelpMarker("Resets the vanilla marriage quests completely, so your next marriage is done the normal vanilla way. "
					           "A vanilla spouse stays married to you through this mod (divorce them in the Spouses tab if you want).");
				} else {
					ImGuiMCP::TextColored(kRed, "Reset the vanilla courtship, wedding and spouse quests?");
					if (ImGuiMCP::Button("Yes, reset")) {
						confirmReset = false;
						Task([]() { Courtship::Get().ResetVanillaMarriage(); });
					}
					ImGuiMCP::SameLine();
					if (ImGuiMCP::Button("Cancel##reset")) confirmReset = false;
				}
				static int pick = 0;
				const auto spouses = Spouses::Get().Snapshot();
				if (!spouses.empty() && ImGuiMCP::TreeNode("Before uninstalling")) {
					std::vector<const char*> names;
					for (auto& sp : spouses) names.push_back(sp.name.c_str());
					pick = std::clamp(pick, 0, static_cast<int>(names.size()) - 1);
					ImGuiMCP::SetNextItemWidth(240.0f);
					ImGuiMCP::Combo("##handback", &pick, names.data(), static_cast<int>(names.size()), -1);
					ImGuiMCP::SameLine();
					if (ImGuiMCP::Button("Hand to vanilla marriage")) {
						const auto ref = spouses[static_cast<std::size_t>(pick)].refID;
						Task([ref]() { Spouses::Get().HandToVanilla(ref); });
					}
					HelpMarker("The vanilla marriage quest holds one spouse. The chosen spouse becomes the vanilla spouse; "
					           "others stay married in name only after you uninstall.");
					ImGuiMCP::TreePop();
				}
			}

			ImGuiMCP::SeparatorText("Marry anyone");
			auto& c = Config();
			if (!c.marryAnyone) {
				ImGuiMCP::TextDisabled("Turned off in Settings.");
				return;
			}
			ImGuiMCP::TextWrapped("Make any adult NPC a marriage candidate. Look at them and press the hotkey (%s), or use the button with them under your crosshair. "
			                      "Then court them normally.", Keys::ToString(c.marryAnyHotkey).c_str());
			if (ImGuiMCP::Button("Make NPC under crosshair marriageable")) {
				Task([]() { Spouses::Get().MarkCrosshairTarget(); });
			}
			const auto cands = Spouses::Get().MarriageableSnapshot();
			if (cands.empty()) return;
			ImGuiMCP::Spacing();
			if (ImGuiMCP::BeginTable("cands", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders, ImVec2{ 0, 0 }, 0.0f)) {
				ImGuiMCP::TableSetupColumn("Candidate", 0, 0.0f, 0);
				ImGuiMCP::TableSetupColumn("##rm", ImGuiTableColumnFlags_WidthFixed, 90.0f, 0);
				ImGuiMCP::TableHeadersRow();
				for (auto& [id, name] : cands) {
					ImGuiMCP::TableNextRow(0, 0.0f);
					ImGuiMCP::TableNextColumn();
					ImGuiMCP::Text("%s", name.c_str());
					ImGuiMCP::TableNextColumn();
					ImGuiMCP::PushID(static_cast<int>(id));
					if (ImGuiMCP::Button("Remove")) Task([id]() { Spouses::Get().RemoveMarriageable(id); });
					ImGuiMCP::PopID();
				}
				ImGuiMCP::EndTable();
			}
		}

		// ---- Settings tab -------------------------------------------------
		void DrawSettings()
		{
			auto& c = Config();
			ImGuiMCP::SeparatorText("Marriage");
			ImGuiMCP::SetNextItemWidth(240.0f);
			const char* ranks[] = { "Acquaintance", "Friend", "Confidant", "Ally", "Lover" };
			if (ImGuiMCP::Combo("Spouse relationship rank", &c.spouseRelationshipRank, ranks, 5, -1)) SettingsChanged();
			Check("Protect spouses", &c.protectSpouses, "Only you can kill them, like vanilla spouses.");
			Check("Lover's Comfort from any spouse", &c.loversComfort, "Sleeping near any spouse gives Lover's Comfort.");
			Check("Notifications", &c.notifications);

			ImGuiMCP::SeparatorText("Store earnings and meals");
			Check("Store earnings", &c.income, "Each spouse earns gold you can ask for with the vanilla store line.");
			ImGuiMCP::BeginDisabled(!c.income);
			ImGuiMCP::SetNextItemWidth(240.0f);
			if (ImGuiMCP::SliderInt("Gold per day", &c.incomePerDay, 0, 500, "%d", 0)) SettingsChanged();
			ImGuiMCP::SetNextItemWidth(240.0f);
			if (ImGuiMCP::SliderInt("Saved up for at most (days, 0 = no cap)", &c.incomeMaxDays, 0, 120, "%d", 0)) SettingsChanged();
			Check("Only while living in one of your houses", &c.incomeOnlyInPlayerHouse);
			ImGuiMCP::EndDisabled();
			Check("Home-cooked meals", &c.meals);
			ImGuiMCP::BeginDisabled(!c.meals);
			ImGuiMCP::SetNextItemWidth(240.0f);
			if (ImGuiMCP::SliderFloat("Hours between meals", &c.mealCooldownHours, 1.0f, 72.0f, "%.0f", 0)) SettingsChanged();
			ImGuiMCP::EndDisabled();

			ImGuiMCP::SeparatorText("Wedding guests");
			Check("Invite guests", &c.guests, "Like vanilla: your friends, your fiance's friends, Dinya Balu and Briehl. "
				"Once the wedding is arranged they walk to the venue and wait there; they go home afterwards.");
			ImGuiMCP::BeginDisabled(!c.guests);
			ImGuiMCP::SetNextItemWidth(240.0f);
			if (ImGuiMCP::SliderInt("Friends from each side", &c.guestFriendsPerSide, 0, 10, "%d", 0)) SettingsChanged();
			HelpMarker("Vanilla invites 3. Friends with the highest relationship rank come first.");
			ImGuiMCP::EndDisabled();
			ImGuiMCP::TextDisabled("Extra guests:");
			Check("Your other spouses", &c.guestSpouses);
			Check("Your followers and housecarls", &c.guestFollowers, "Current followers (including Slop Follower Framework) and housecarls assigned to you.");
			Check("Your fiance's family", &c.guestFamily, "Relatives from the game's relationship data (parents, children, siblings, spouses, cousins, in-laws).");
			Check("Members of your guilds and factions", &c.guestFactions,
				"Groups you belong to: Companions, College of Winterhold, Thieves Guild, Dark Brotherhood, Blades, Imperial Legion, Stormcloaks, "
				"Dawnguard or Volkihar.\nSolstheim groups once you stand well with them: Skaal (The Fate of the Skaal), Tel Mithryn (Old Friends), "
				"Raven Rock (Served Cold), Thirsk Mead Hall (Retaking Thirsk).\nLeaders come first.");
			ImGuiMCP::BeginDisabled(!c.guestFactions);
			ImGuiMCP::SetNextItemWidth(240.0f);
			if (ImGuiMCP::SliderInt("Members from each faction", &c.guestFactionEach, 0, 10, "%d", 0)) SettingsChanged();
			ImGuiMCP::EndDisabled();
			Check("Jarls and stewards where you are thane", &c.guestJarls, "The current jarl and steward of every hold where you are thane.");
			ImGuiMCP::SetNextItemWidth(240.0f);
			if (ImGuiMCP::SliderInt("Maximum guests (0 = no cap)", &c.guestMaxCount, 0, 46, "%d", 0)) SettingsChanged();
			HelpMarker("Hard cap on total wedding guests across all enabled groups (0 = disabled). When set above 0, this overrides "
				"'Limit guests to the number of seats' (per-group limits like Friends/Faction members still apply). "
				"Overflow guests without a chair will sit on the ground.");
			ImGuiMCP::SetNextItemWidth(240.0f);
			if (ImGuiMCP::SliderInt("Wait for guests (seconds)", &c.guestWaitSeconds, 10, 900, "%d", 0)) SettingsChanged();
			HelpMarker("On the wedding day the ceremony starts when every guest has arrived at the venue, or after this wait with whoever made it.");
			ImGuiMCP::BeginDisabled(c.guestMaxCount > 0);
			Check("Limit guests to the number of seats", &c.guestLimitToSeats,
				"Only as many guests as the venue has seats (counted once the venue is loaded). Guests are taken in this order: your friends, "
				"your fiance's friends, spouses, followers and housecarls, family, factions, jarls. Off: everyone comes and those without a seat sit on the ground.\n"
				"(Overridden when Maximum guests is above 0.)");
			ImGuiMCP::EndDisabled();

			ImGuiMCP::SeparatorText("Homes");
			Check("Only list houses I have a key for", &c.onlyOwnedHouses, "Hearthfire houses are always listed when Hearthfire is loaded.");

			ImGuiMCP::SeparatorText("Divorce");
			const char* dranks[] = { "Archnemesis", "Enemy", "Foe", "Rival", "Acquaintance", "Friend" };
			int dr = std::clamp(c.divorceRelationshipRank + 4, 0, 5);
			ImGuiMCP::SetNextItemWidth(240.0f);
			if (ImGuiMCP::Combo("Relationship after divorce", &dr, dranks, 6, -1)) {
				c.divorceRelationshipRank = dr - 4;
				SettingsChanged();
			}
			Check("They can be courted again later", &c.divorceKeepMarriageable);

			ImGuiMCP::SeparatorText("Marry anyone");
			Check("Allow making any NPC a marriage candidate", &c.marryAnyone);
			Check("Raise them to Friend if needed", &c.marryAnyoneRaiseToFriend, "Courtship dialogue usually needs at least Friend.");

			ImGuiMCP::SeparatorText("Compatibility");
			Check("Spouses take off the Amulet of Mara", &c.removeMaraAmuletFromSpouses,
				"For JaySerpa's Amulets of Mara: NPCs who are married to you stop wearing the amulet that marks them as available.");
			Check("Last chosen home wins (Slop Follower Framework)", &c.homeLastChoiceWithSFF,
				"For spouses who are also Slop Follower Framework followers. On: the home chosen last is used. "
				"A custom home set in SFF replaces the marriage home when SFF dismisses them, if the marriage home was chosen before they joined SFF. "
				"A marriage home chosen later replaces the SFF home right away; if you choose it while they're following, it replaces the SFF home when they're dismissed. "
				"SFF isn't changed by this, so SFF's own window keeps showing its home name. "
				"Off: SFF's custom home always wins while they're dismissed, and \"Send to marriage home\" sends them back.");

			ImGuiMCP::SeparatorText("Interface");
			ImGuiMCP::SetNextItemWidth(240.0f);
			if (ImGuiMCP::SliderFloat("Window opacity", &c.windowOpacity, 0.2f, 1.0f, "%.2f", 0)) SettingsChanged();
			KeyBind("Open this window", &c.menuHotkey);
			KeyBind("Make crosshair NPC marriageable", &c.marryAnyHotkey);
		}

		// ---- Compatibility tab ---------------------------------------------
		void DrawCompat()
		{
			const auto st = Courtship::Get().Status();
			ImGuiMCP::SeparatorText("Requirements");
			auto req = [](bool a_ok, const char* a_name, const char* a_why) {
				ImGuiMCP::TextColored(a_ok ? kGreen : kRed, "%s %s", a_ok ? "OK     " : "MISSING", a_name);
				if (!a_ok) {
					ImGuiMCP::SameLine();
					ImGuiMCP::TextDisabled("- %s", a_why);
				}
			};
			req(Forms::Get().pluginLoaded, "SlopMultipleMarriages.esp", "enable it in your load order (dialogue and spouse factions)");
			req(st.papyrusUtil, "PapyrusUtil", "needed to send spouses to a house");
			req(Forms::Get().hearthFires, "Hearthfire", "optional; adds Lakeview, Windstad and Heljarchen as homes");
			if (Forms::Get().sffManaged) {
				ImGuiMCP::TextColored(kGreen, "OK      Slop Follower Framework (spouses can follow you)");
				if (Config().homeLastChoiceWithSFF) {
					ImGuiMCP::TextColored(kGreen, "      home: last choice wins");
				} else {
					ImGuiMCP::TextColored(kGrey, "      home: SFF's home wins while dismissed");
				}
			}

			ImGuiMCP::SeparatorText("Your load order");
			const auto& list = Compat::Findings();
			if (list.empty()) {
				ImGuiMCP::TextColored(kGreen, "No other plugins touch the marriage quests or factions.");
				return;
			}
			if (ImGuiMCP::BeginTable("compat", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders, ImVec2{ 0, 0 }, 0.0f)) {
				ImGuiMCP::TableSetupColumn("Plugin", ImGuiTableColumnFlags_WidthFixed, 300.0f, 0);
				ImGuiMCP::TableSetupColumn("Note", 0, 0.0f, 0);
				ImGuiMCP::TableHeadersRow();
				for (auto& x : list) {
					ImGuiMCP::TableNextRow(0, 0.0f);
					ImGuiMCP::TableNextColumn();
					ImGuiMCP::TextColored(x.severity >= 2 ? kRed : x.severity == 1 ? kYellow : kGrey, "%s", x.plugin.c_str());
					ImGuiMCP::TableNextColumn();
					ImGuiMCP::TextWrapped("%s", x.what.c_str());
				}
				ImGuiMCP::EndTable();
			}
			ImGuiMCP::TextDisabled("Yellow: edits a vanilla marriage quest; usually fine, test a wedding. Red: likely conflict.");
		}

		void DrawContent()
		{
			PollBinder();
			if (ImGuiMCP::BeginTabBar("##mmtabs", 0)) {
				if (ImGuiMCP::BeginTabItem("Spouses", nullptr, 0)) { DrawSpouses(); ImGuiMCP::EndTabItem(); }
				if (ImGuiMCP::BeginTabItem("Courtship", nullptr, 0)) { DrawCourtship(); ImGuiMCP::EndTabItem(); }
				if (ImGuiMCP::BeginTabItem("Settings", nullptr, 0)) { DrawSettings(); ImGuiMCP::EndTabItem(); }
				const auto n = std::ranges::count_if(Compat::Findings(), [](const Compat::Finding& x) { return x.severity >= 2; });
				const auto label = n ? fmt::format("Compatibility ({})###compat", n) : std::string("Compatibility###compat");
				if (ImGuiMCP::BeginTabItem(label.c_str(), nullptr, 0)) { DrawCompat(); ImGuiMCP::EndTabItem(); }
				ImGuiMCP::EndTabBar();
			}
		}

		void __stdcall RenderSection() { DrawContent(); }

		void __stdcall RenderWindow()
		{
			auto* vp = ImGuiMCP::GetMainViewport();
			ImGuiMCP::SetNextWindowPos(ImVec2{ vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f }, ImGuiCond_FirstUseEver, ImVec2{ 0.5f, 0.5f });
			ImGuiMCP::SetNextWindowSize(ImVec2{ vp->Size.x * 0.5f, vp->Size.y * 0.6f }, ImGuiCond_FirstUseEver);
			ImGuiMCP::SetNextWindowBgAlpha(Config().windowOpacity);
			bool open = true;
			if (ImGuiMCP::Begin("Slop Multiple Marriages##MM", &open, ImGuiWindowFlags_NoCollapse)) {
				DrawContent();
			}
			ImGuiMCP::End();
			if (!open && g_window) {
				g_window->IsOpen = false;
				g_bind = {};
				g_confirmDivorce = 0;
			}
		}
	}

	void Register()
	{
		if (!SKSEMenuFramework::IsInstalled()) {
			logger::warn("SKSE Menu Framework not installed; UI disabled (dialogue and the vanilla flow still work)");
			return;
		}
		SKSEMenuFramework::SetSection("Slop Multiple Marriages");
		SKSEMenuFramework::AddSectionItem("Spouses & Settings", RenderSection);
		g_window = SKSEMenuFramework::AddWindow(RenderWindow);
		logger::info("UI registered");
	}

	bool IsBinding() { return g_bind.target != nullptr; }

	void Toggle()
	{
		if (g_window) {
			g_window->IsOpen = !g_window->IsOpen;
			if (!g_window->IsOpen) g_bind = {};
		}
	}

	void Close()
	{
		if (g_window) {
			g_window->IsOpen = false;
			g_bind = {};
			g_confirmDivorce = 0;
		}
	}
}
