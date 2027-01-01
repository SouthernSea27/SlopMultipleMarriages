#include "UI.h"
#include "Compat.h"
#include "Config.h"
#include "Courtship.h"
#include "Divorce.h"
#include "Forms.h"
#include "Spouses.h"

// Pulls in <windows.h>; must come after CommonLib (PCH.h is force-included).
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <mutex>
#include "SKSEMenuFramework.h"

namespace MM::Compat
{
	bool HasMenuFramework() { return SKSEMenuFramework::IsInstalled(); }
}

namespace MM::UI
{
	using namespace ImGuiMCP;
	using Home = Forms::Home;

	namespace ui
	{
		using namespace ImGuiMCP;

		struct ScopedSlopDarkTheme
		{
			explicit ScopedSlopDarkTheme(float bgAlpha = 0.94f)
			{
				PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.f, 10.f));
				PushStyleVar(ImGuiStyleVar_ChildRounding, 5.f);
				PushStyleVar(ImGuiStyleVar_FrameRounding, 4.f);
				PushStyleVar(ImGuiStyleVar_GrabRounding, 4.f);
				PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.f, 4.f));
				PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.f, 6.f));

				PushStyleColor(ImGuiCol_Text, ImVec4(0.92f, 0.93f, 0.96f, 1.00f));
				PushStyleColor(ImGuiCol_TextDisabled, ImVec4(0.60f, 0.62f, 0.68f, 1.00f));
				PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.06f, 0.06f, 0.08f, bgAlpha));
				PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.06f, 0.06f, 0.08f, bgAlpha));
				PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.07f, 0.07f, 0.09f, 0.98f));
				PushStyleColor(ImGuiCol_Border, ImVec4(0.20f, 0.22f, 0.27f, 0.85f));
				PushStyleColor(ImGuiCol_TitleBg, ImVec4(0.07f, 0.08f, 0.10f, 1.00f));
				PushStyleColor(ImGuiCol_TitleBgActive, ImVec4(0.11f, 0.13f, 0.17f, 1.00f));
				PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.12f, 0.13f, 0.16f, 1.00f));
				PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.16f, 0.18f, 0.22f, 1.00f));
				PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.20f, 0.23f, 0.29f, 1.00f));
				PushStyleColor(ImGuiCol_Header, ImVec4(0.13f, 0.15f, 0.19f, 1.00f));
				PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.18f, 0.21f, 0.27f, 1.00f));
				PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0.22f, 0.26f, 0.34f, 1.00f));
				PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.16f, 0.20f, 1.00f));
				PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.23f, 0.29f, 1.00f));
				PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.24f, 0.42f, 0.68f, 1.00f));
				PushStyleColor(ImGuiCol_Tab, ImVec4(0.11f, 0.12f, 0.15f, 1.00f));
				PushStyleColor(ImGuiCol_TabHovered, ImVec4(0.20f, 0.24f, 0.31f, 1.00f));
				PushStyleColor(ImGuiCol_TabActive, ImVec4(0.18f, 0.25f, 0.38f, 1.00f));
				PushStyleColor(ImGuiCol_TabUnfocused, ImVec4(0.09f, 0.10f, 0.13f, 1.00f));
				PushStyleColor(ImGuiCol_TabUnfocusedActive, ImVec4(0.14f, 0.17f, 0.23f, 1.00f));
				PushStyleColor(ImGuiCol_CheckMark, ImVec4(0.45f, 0.70f, 1.00f, 1.00f));
				PushStyleColor(ImGuiCol_SliderGrab, ImVec4(0.42f, 0.65f, 0.95f, 1.00f));
			}

			~ScopedSlopDarkTheme()
			{
				PopStyleColor(24);
				PopStyleVar(6);
			}
		};

		inline ImVec4 CardBg(float a_bgAlpha)
		{
			return ImVec4(0.095f, 0.100f, 0.125f, 0.96f * a_bgAlpha);
		}

		struct ScopedCard
		{
			bool open{ false };

			ScopedCard(const char* a_id, float a_bgAlpha, ImVec2 a_size = ImVec2{ 0.0f, 0.0f }, ImGuiWindowFlags a_flags = 0)
			{
				PushStyleColor(ImGuiCol_ChildBg, CardBg(a_bgAlpha));
				open = BeginChild(a_id, a_size, ImGuiChildFlags_Border, a_flags);
			}

			~ScopedCard()
			{
				EndChild();
				PopStyleColor(1);
			}

			explicit operator bool() const { return open; }
		};

		// Label left, control right. Draw the control right after this call.
		inline void Row(const char* label)
		{
			const float em = GetFontSize();
			const float left = GetCursorPosX();
			const float full = GetContentRegionAvail().x;
			const float col = full * 0.42f < em * 13.0f ? full * 0.42f : em * 13.0f;
			AlignTextToFramePadding();
			TextUnformatted(label);
			SameLine(left + col);
			const float avail = GetContentRegionAvail().x;
			SetNextItemWidth(avail < em * 12.5f ? avail : em * 12.5f);
		}

		// Replaces TextDisabled for readable secondary text (75% alpha).
		inline void HelpText(const char* text)
		{
			ImVec4 c = *GetStyleColorVec4(ImGuiCol_Text);
			c.w *= 0.75f;
			PushStyleColor(ImGuiCol_Text, c);
			TextWrapped("%s", text);
			PopStyleColor();
		}

		inline void HelpTextInline(const char* text)
		{
			ImVec4 c = *GetStyleColorVec4(ImGuiCol_Text);
			c.w *= 0.75f;
			PushStyleColor(ImGuiCol_Text, c);
			TextUnformatted(text);
			PopStyleColor();
		}

		inline void Tip(const char* text)
		{
			if (text && *text) SetItemTooltip("%s", text);
		}
	}

	namespace
	{
		MENU_WINDOW g_window = nullptr;

		constexpr ImVec4 kGreen{ 0.45f, 0.85f, 0.45f, 1.0f };
		constexpr ImVec4 kYellow{ 0.95f, 0.80f, 0.35f, 1.0f };
		constexpr ImVec4 kRed{ 0.95f, 0.40f, 0.40f, 1.0f };
		constexpr ImVec4 kGrey{ 0.60f, 0.60f, 0.60f, 1.0f };
		constexpr ImVec4 kBlue{ 0.50f, 0.70f, 1.00f, 1.0f };
		constexpr ImVec4 kPink{ 0.95f, 0.60f, 0.75f, 1.0f };

		enum TabIndex : int
		{
			kTabSpouses = 0,
			kTabWedding = 1,
			kTabSettings = 2,
			kTabTools = 3
		};

		enum SettingsSection : int
		{
			kSecMarriage = 0,
			kSecHomeLife = 1,
			kSecGuests = 2,
			kSecInterface = 3
		};

		enum class ConfirmKind : int
		{
			kNone = 0,
			kDivorce,
			kReleaseAll,
			kResetVanilla,
			kCallOff,
			kHandToVanilla,
			kRemoveVenue
		};

		struct ConfirmRequest
		{
			ConfirmKind   kind{ ConfirmKind::kNone };
			bool          openPending{ false };
			RE::FormID    targetID{ 0 };
			int           venueIndex{ 0 };
			std::string   targetName;
			std::int32_t  divorcePenalty{ 0 };
			bool          divorcePenaltyLocked{ false };
			std::uint64_t releaseGen{ 0 };
		};

		struct ViewState
		{
			RE::FormID     selectedSpouse{ 0 };
			char           spouseFilter[64]{};
			int            openTab{ -1 };
			int            openSection{ -1 };
			bool           autoTabChecked{ false };
			bool           showGuests{ false };
			int            lastFixedGuestMax{ 20 };
			RE::FormID     handbackSpouse{ 0 };
			ConfirmRequest confirm{};
		};

		ViewState g_windowState{};
		ViewState g_sectionState{};

		// ---- Crosshair snapshot (locked FormID + name captured when menu opens) ----
		struct CrosshairSnapshot
		{
			RE::FormID  formID{ 0 };
			std::string name;
		};

		std::mutex        g_crosshairLock;
		CrosshairSnapshot g_crosshairSnapshot{};
		std::atomic<std::uint64_t> g_releaseGen{ 0 };
		std::atomic<std::uint64_t> g_activeReleaseGen{ 0 };
		std::atomic<std::int64_t>  g_lastUiFrameMs{ 0 };
		std::atomic<bool>          g_isBinding{ false };
		std::atomic<bool>          g_bindCancelled{ false };
		std::atomic<bool>          g_wantTextInput{ false };
		std::chrono::steady_clock::time_point g_lastSectionFrame{};

		std::int64_t NowMs()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::steady_clock::now().time_since_epoch()).count();
		}

		void Task(std::function<void()> a_fn) { SKSE::GetTaskInterface()->AddTask(std::move(a_fn)); }

		CrosshairSnapshot GetCrosshairSnapshot()
		{
			std::scoped_lock l(g_crosshairLock);
			return g_crosshairSnapshot;
		}

		void RequestCrosshairSnapshot()
		{
			Task([]() {
				CrosshairSnapshot snap{};
				if (auto* a = Util::CrosshairActor(); a && !a->IsPlayerRef() && !a->IsDead() && !a->IsChild()) {
					snap.formID = a->GetFormID();
					snap.name = a->GetDisplayFullName();
					if (snap.name.empty()) snap.name = "NPC";
				}
				std::scoped_lock l(g_crosshairLock);
				g_crosshairSnapshot = std::move(snap);
			});
		}

		void SettingsChanged()
		{
			Config().Save();
			Task([]() { Config().ApplyToGame(); });
		}

		void Check(const char* a_label, bool* a_v, const char* a_help = nullptr)
		{
			const bool c = Checkbox(a_label, a_v);
			ui::Tip(a_help);
			if (c) SettingsChanged();
		}

		bool ContainsCaseInsensitive(std::string_view a_haystack, std::string_view a_needle)
		{
			if (a_needle.empty()) return true;
			auto it = std::search(
				a_haystack.begin(), a_haystack.end(),
				a_needle.begin(), a_needle.end(),
				[](unsigned char a, unsigned char b) {
					return std::tolower(a) == std::tolower(b);
				});
			return it != a_haystack.end();
		}

		void RequestConfirm(ViewState& a_state, ConfirmKind a_kind, RE::FormID a_targetID = 0, std::string a_name = {}, int a_venueIndex = 0)
		{
			a_state.confirm = {};
			a_state.confirm.kind = a_kind;
			a_state.confirm.openPending = true;
			a_state.confirm.targetID = a_targetID;
			a_state.confirm.targetName = std::move(a_name);
			a_state.confirm.venueIndex = a_venueIndex;

			if (a_kind == ConfirmKind::kReleaseAll) {
				const auto gen = ++g_releaseGen;
				g_activeReleaseGen.store(gen);
				a_state.confirm.releaseGen = gen;
				Task([gen]() {
					Spouses::Get().CancelRelease();
					Spouses::Get().PrepareRelease();
					if (g_activeReleaseGen.load() != gen) {
						Spouses::Get().CancelRelease();
					}
				});
			}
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
			if (g_bindCancelled.exchange(false)) {
				g_bind = {};
			}
			if (!g_bind.target) {
				g_isBinding.store(false);
				return;
			}
			g_isBinding.store(true);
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

		void DrawKeyBindRow(const char* a_label, Keys::Hotkey* a_hk)
		{
			PushID(a_label);
			TableNextRow(0, 0.0f);
			TableNextColumn();
			AlignTextToFramePadding();
			TextUnformatted(a_label);

			TableNextColumn();
			AlignTextToFramePadding();
			if (g_bind.target == a_hk) {
				std::string sofar;
				for (auto c : g_bind.order) sofar += (sofar.empty() ? "" : " + ") + Keys::CodeName(c);
				TextColored(kYellow, "%s", sofar.empty() ? "Press 1-2 keys (Esc cancels)..." : (sofar + " (release)").c_str());
			} else {
				TextColored(kBlue, "%s", Keys::ToString(*a_hk).c_str());
			}

			TableNextColumn();
			if (g_bind.target != a_hk) {
				BeginDisabled(g_bind.target != nullptr);
				if (Button("Bind")) {
					g_bind = {};
					g_bind.target = a_hk;
					g_bind.settle = 2;
					g_bindCancelled.store(false);
					g_isBinding.store(true);
				}
				SameLine();
				if (Button("Clear")) {
					*a_hk = {};
					Config().Save();
				}
				EndDisabled();
			}
			PopID();
		}

		// ---- Shared helpers for Spouse status ----
		struct SpouseStatusInfo
		{
			std::string text;
			ImVec4      color{ kGrey };
			int         priority{ 99 };  // 1..5, 99 = none
			const char* marker{ "" };    // "!" for priorities 1-2, "*" for vanilla
		};

		SpouseStatusInfo GetSpouseStatus(const Spouse& s)
		{
			const auto& c = Config();
			if (s.newlywed) return { "Choose a home", kYellow, 1, " !" };
			if (!c.homeLastChoiceWithSFF && s.sffLeftover) return { "Dismissed", kYellow, 2, " !" };
			if (s.sffManaged) return { "Following", kBlue, 3, "" };
			if (!s.vanillaSpouse) {
				const bool mealReady = c.meals && s.MealReady();
				const auto gold = c.income ? s.PendingIncome() : 0;
				if (mealReady && gold > 0) return { fmt::format("Meal, {} gold", gold), kGreen, 4, "" };
				if (mealReady) return { "Meal", kGreen, 4, "" };
				if (gold > 0) return { fmt::format("{} gold", gold), kGreen, 4, "" };
			}
			if (s.vanillaSpouse) return { "Vanilla", kBlue, 5, " *" };
			return { "", kGrey, 99, "" };
		}

		const char* DivorceRankName(int a_rank)
		{
			static const char* kNames[] = { "Archnemesis", "Enemy", "Foe", "Rival", "Acquaintance", "Friend" };
			return kNames[std::clamp(a_rank + 4, 0, 5)];
		}

		// ---- Spouses tab --------------------------------------------------
		void DrawSpouseDetail(ViewState& a_state, const Spouse& s)
		{
			const auto ref = s.refID;
			const auto& c = Config();
			const float em = GetFontSize();

			// 1. Name (+ vanilla tag)
			TextColored(kPink, "%s", s.name.c_str());
			if (s.vanillaSpouse) {
				SameLine();
				TextColored(kBlue, "(vanilla spouse)");
				ui::Tip("Held by the vanilla marriage quest (RelationshipMarriageFIN).");
			}

			// 2. One line: location, then Married N days ago
			const auto days = static_cast<int>(GameDaysPassed() - s.marriedDay);
			const std::string loc = s.loaded
				? fmt::format("Nearby ({:.0f} units)", s.distance)
				: (s.location.empty() ? std::string("Elsewhere") : s.location);
			const std::string meta = fmt::format("{} - Married {} day{} ago", loc, days, days == 1 ? "" : "s");
			ui::HelpText(meta.c_str());

			// 3. Callout (only if needed)
			if (s.newlywed) {
				TextColored(kYellow, "Just married: talk to them to choose where you'll live.");
			} else if (s.sffManaged) {
				TextColored(kBlue, "Following you (Slop Follower Framework).");
				ui::Tip("SFF manages their protection and location while following. Their marriage home applies again when dismissed.");
			} else if (!c.homeLastChoiceWithSFF && s.sffLeftover) {
				TextColored(kYellow, "Dismissed by Slop Follower Framework.");
				ui::Tip("SFF may keep them at a custom home. Click below to clear SFF's leftover package and apply their marriage home.");
				if (Button("Send to marriage home")) Task([ref]() { Spouses::Get().SendToMarriageHome(ref); });
			}

			// 4. Buttons: Summon, Teleport to
			Spacing();
			if (Button("Summon")) Task([ref]() { Spouses::Get().Summon(ref); });
			ui::Tip("Move this spouse to your current location.");
			SameLine();
			if (Button("Teleport to")) {
				Close();
				Task([ref]() { Spouses::Get().TeleportTo(ref); });
			}
			ui::Tip("Close the menu and travel to this spouse.");

			Spacing();
			Separator();

			// 5. Home dropdown (full width)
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
				labels.push_back(options[i] == Home::kVanilla ? "Vanilla (marriage quest decides)" : Forms::HomeName(options[i]));
				if (!showSffHome && options[i] == s.home) current = static_cast<int>(i);
			}
			int sffHomeIndex = -1;
			if (showSffHome) {
				sffHomeIndex = static_cast<int>(labels.size());
				labels.push_back("Slop Follower Framework home");
				current = sffHomeIndex;
			}
			ui::HelpTextInline("Lives at");
			SetNextItemWidth(-FLT_MIN);
			if (Combo("##livesat", &current, labels.data(), static_cast<int>(labels.size()), -1)) {
				if (current != sffHomeIndex) {
					const auto h = options[static_cast<std::size_t>(current)];
					Task([ref, h]() { Spouses::Get().SetHome(ref, h); });
				}
			}
			ui::Tip("Player houses use vanilla AI packages (needs PapyrusUtil). 'Stay where they are now' works for any home including modded ones.");

			// 6. Earnings and meal (hidden for vanilla spouses)
			if (!s.vanillaSpouse && (c.income || c.meals)) {
				Spacing();
				bool anyReady = false;
				if (c.income) {
					const auto gold = s.PendingIncome();
					if (gold > 0) {
						anyReady = true;
						TextColored(kGreen, "Earnings: %d gold waiting", gold);
					} else {
						ui::HelpText(fmt::format("Earnings: none yet ({} gold per day)", c.incomePerDay).c_str());
					}
				}
				if (c.meals) {
					if (s.MealReady()) {
						anyReady = true;
						TextColored(kGreen, "Meal: ready");
					} else {
						ui::HelpText(fmt::format("Meal: in {:.0f} hours", s.HoursUntilMeal()).c_str());
					}
				}
				if (anyReady) {
					ui::HelpText("Talk to them to collect.");
				}
			}

			// 7. Divorce... -> shared modal
			Spacing();
			Separator();
			if (Button("Divorce...", ImVec2{ 0.0f, 0.0f })) {
				RequestConfirm(a_state, ConfirmKind::kDivorce, ref, s.name);
				a_state.confirm.divorcePenalty = Divorce::Get().ComputePenaltyForGold(s.arrangementGold);
				a_state.confirm.divorcePenaltyLocked = s.arrangementGold >= 0;
			}
			ui::Tip("Open a confirmation dialog to end this marriage.");
			(void)em;
		}

		void DrawAnnulmentDebts(float a_bgAlpha)
		{
			const auto debts = Divorce::Get().Snapshot();
			if (debts.empty()) return;

			Spacing();
			ui::ScopedCard debtCard("##annulment_debts_card", a_bgAlpha, ImVec2{ 0.0f, 0.0f });
			if (!debtCard) return;

			TextColored(kYellow, "Pending Marital Annulments");
			if (!Config().divorcePenalties) {
				SameLine();
				TextColored(kGrey, "(Paused - Divorce penalties off)");
			}
			ui::HelpText("Settle via Maramal in Riften or directly with the button below to clear the debt and stop hired thugs.");
			const float now = GameDaysPassed();
			for (const auto& d : debts) {
				PushID(static_cast<int>(d.spouse));
				std::string status;
				ImVec4 col{ 0.72f, 0.72f, 0.72f, 1.0f };
				switch (d.state) {
				case DivorceDebt::State::kPendingCourier: {
					const float hrs = std::max(0.0f, (d.triggerDay - now) * 24.0f);
					status = hrs > 0.5f
						? fmt::format("Courier due in ~{:.0f} h", hrs)
						: std::string("Courier seeking you in town");
					break;
				}
				case DivorceDebt::State::kCourierSent:
					status = "Courier on the way";
					col = kYellow;
					break;
				case DivorceDebt::State::kAwaitingChoice:
					status = "Awaiting decision";
					col = kYellow;
					break;
				case DivorceDebt::State::kCourierAbandoned:
					status = "Settle with Maramal / F8 (no thugs)";
					col = kYellow;
					break;
				case DivorceDebt::State::kGracePeriod: {
					const float hrs = std::max(0.0f, (d.deadlineDay - now) * 24.0f);
					status = fmt::format("Pay Maramal within {:.0f} h", hrs);
					col = kYellow;
					break;
				}
				case DivorceDebt::State::kDefaulted:
					status = "Overdue (wilderness thugs active)";
					col = kRed;
					break;
				case DivorceDebt::State::kRefused:
					status = "Refused (permanent ban; thugs active)";
					col = kRed;
					break;
				}
				Text("%s - %d gold  ", d.name.c_str(), d.amount);
				SameLine();
				TextColored(col, "(%s)", status.c_str());
				SameLine();
				const std::string btn = fmt::format("Pay {} gold##pay", d.amount);
				if (Button(btn.c_str(), ImVec2{ 0.0f, 0.0f })) {
					const auto spID = d.spouse;
					Task([spID]() { Divorce::Get().PayDebt(spID, true); });
				}
				ui::Tip("Pay this marital annulment settlement now (equivalent to paying Maramal in Riften).");
				PopID();
			}
		}

		void DrawSpouses(ViewState& a_state, float a_bgAlpha)
		{
			const auto list = Spouses::Get().Snapshot();
			if (list.empty()) {
				ui::HelpText("You're not married yet. Wear an Amulet of Mara, court someone, and have Maramal hold the ceremony "
				             "at the Temple of Mara in Riften. You can marry as many people as you like.");
				Spacing();
				if (Button("Open Wedding tab")) {
					a_state.openTab = kTabWedding;
				}
				DrawAnnulmentDebts(a_bgAlpha);
				return;
			}

			auto sel = a_state.selectedSpouse;
			if (std::ranges::none_of(list, [sel](const Spouse& s) { return s.refID == sel; })) {
				sel = list.front().refID;
				a_state.selectedSpouse = sel;
			}

			const float em = GetFontSize();
			const float availX = GetContentRegionAvail().x;
			const float leftW = std::clamp(availX * 0.45f, em * 10.0f, em * 20.0f);
			const bool showStatusCol = leftW >= em * 15.0f;

			{
				ui::ScopedCard leftCard("##spouse_list_card", a_bgAlpha, ImVec2{ leftW, 0.0f });
				if (leftCard) {
					if (list.size() >= 6) {
						SetNextItemWidth(-FLT_MIN);
						InputTextWithHint("##spouseFilter", "Filter spouses...", a_state.spouseFilter, sizeof(a_state.spouseFilter), 0, nullptr, nullptr);
						Spacing();
					} else {
						a_state.spouseFilter[0] = '\0';
					}

					const int cols = showStatusCol ? 2 : 1;
					if (BeginTable("##spousetable", cols, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY, ImVec2{ 0.0f, 0.0f }, 0.0f)) {
						TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.0f, 0);
						if (showStatusCol) {
							TableSetupColumn("Status", ImGuiTableColumnFlags_WidthStretch, 0.85f, 0);
						}
						TableHeadersRow();

						const std::string_view filter{ a_state.spouseFilter };
						for (const auto& s : list) {
							if (!ContainsCaseInsensitive(s.name, filter)) continue;
							const auto st = GetSpouseStatus(s);
							TableNextRow(0, 0.0f);
							PushID(static_cast<int>(s.refID));
							TableNextColumn();
							std::string label = showStatusCol ? s.name : (s.name + st.marker);
							if (Selectable(label.c_str(), s.refID == sel, ImGuiSelectableFlags_SpanAllColumns, ImVec2{ 0.0f, 0.0f })) {
								a_state.selectedSpouse = s.refID;
								sel = s.refID;
							}
							// Row tooltip: full status, current home, and current location
							const std::string homeLabel = s.homeFromSFF && Config().homeLastChoiceWithSFF
								? "Slop Follower Framework home"
								: (s.home == Home::kVanilla ? "Vanilla" : Forms::HomeName(s.home));
							const std::string locLabel = s.loaded
								? fmt::format("Nearby ({:.0f} units)", s.distance)
								: (s.location.empty() ? std::string("Elsewhere") : s.location);
							const std::string tip = st.text.empty()
								? fmt::format("Home: {}\nLocation: {}", homeLabel, locLabel)
								: fmt::format("Status: {}\nHome: {}\nLocation: {}", st.text, homeLabel, locLabel);
							ui::Tip(tip.c_str());

							if (showStatusCol) {
								TableNextColumn();
								if (!st.text.empty()) {
									TextColored(st.color, "%s", st.text.c_str());
								}
							}
							PopID();
						}
						EndTable();
					}
				}
			}

			SameLine();

			{
				ui::ScopedCard detailCard("##spouse_detail_card", a_bgAlpha, ImVec2{ 0.0f, 0.0f });
				if (detailCard) {
					for (const auto& s : list) {
						if (s.refID == sel) {
							DrawSpouseDetail(a_state, s);
							break;
						}
					}
					DrawAnnulmentDebts(a_bgAlpha);
				}
			}
		}

		// ---- Wedding tab --------------------------------------------------
		void DrawNextStep(const CourtshipStatus& st)
		{
			if (Divorce::Get().HasOpenDebt()) {
				const auto summary = Divorce::Get().DebtBlockSummary();
				if (!summary.empty()) {
					TextColored(kYellow, "%s", summary.c_str());
					if (!st.vanillaUsed && st.vanillaAvailable) {
						ui::HelpText("Note: the vanilla courtship quest is still active with no spouse left, so vanilla proposal dialogue is not controlled by this mod.");
					}
					return;
				}
			}
			if (!st.vanillaUsed && st.vanillaAvailable) {
				TextColored(kGreen, "Your next marriage is the normal vanilla one (Amulet of Mara, Maramal, the Temple of Mara).");
			} else if (!st.vanillaUsed && !st.vanillaAvailable && st.spouseCount == 0 && st.fiance.empty()) {
				TextColored(kYellow, "The vanilla courtship quest isn't running in this save, so this mod handles your first marriage too (no donation). "
				                     "Wear an Amulet of Mara and talk to a marriage candidate.");
			} else if (st.vanillaEngaged) {
				TextColored(kYellow, "You're engaged the vanilla way: finish that wedding first.");
			} else if (st.permission) {
				TextColored(kGreen, "Maramal gave his blessing: wear an Amulet of Mara and propose to someone.");
			} else {
				TextWrapped("To marry again, ask Maramal at the Temple of Mara in Riften and donate %d gold (1000 for each spouse you have).", st.price);
				if (!st.canRemarry && st.spouseCount == 0) {
					ui::HelpText("No spouse found yet.");
				}
			}
		}

		void DrawGuestsRow(ViewState& a_state, const CourtshipStatus& st)
		{
			ui::Row("Guests");
			Text("%zu invited", st.guests.size());
			if (!st.guests.empty()) {
				SameLine();
				if (Button(a_state.showGuests ? "Hide###guest_view" : "View###guest_view")) {
					a_state.showGuests = !a_state.showGuests;
				}
			}
			SameLine();
			if (Button("Guest settings")) {
				a_state.openTab = kTabSettings;
				a_state.openSection = kSecGuests;
			}
			ui::Tip("Jump to Settings -> Wedding Guests.");

			if (a_state.showGuests && !st.guests.empty()) {
				const float em = GetFontSize();
				Indent(em * 1.2f);
				for (const auto& [name, why] : st.guests) {
					TextWrapped("- %s - %s", name.c_str(), why.c_str());
				}
				Unindent(em * 1.2f);
			}
		}

		void DrawOfficiantRow(const CourtshipStatus& st, const CrosshairSnapshot& snap)
		{
			// Officiant dropdown: Maramal, crosshair target (if valid), current custom officiant (if someone else)
			struct OffChoice
			{
				RE::FormID  id;
				std::string label;
			};
			std::vector<OffChoice> offChoices;
			offChoices.push_back({ 0, "Maramal" });
			int currentOff = 0;

			if (st.officiantIsCustom && st.officiantID != 0) {
				currentOff = static_cast<int>(offChoices.size());
				offChoices.push_back({ st.officiantID, st.officiant });
			}
			if (snap.formID != 0 && snap.formID != st.officiantID && snap.formID != st.fianceID) {
				offChoices.push_back({ snap.formID, fmt::format("{} (crosshair)", snap.name) });
			}

			std::vector<const char*> offLabels;
			for (const auto& o : offChoices) offLabels.push_back(o.label.c_str());
			ui::Row("Officiant");
			if (Combo("##officiant", &currentOff, offLabels.data(), static_cast<int>(offLabels.size()), -1)) {
				const RE::FormID chosenID = offChoices[static_cast<std::size_t>(currentOff)].id;
				Task([chosenID]() { Courtship::Get().SetOfficiant(chosenID); });
			}
			ui::Tip("Close this menu, look at an NPC with your crosshair, and reopen to pick them here. Non-Maramal officiants use their voice if available or silent subtitles.");
		}

		void DrawPlanner(ViewState& a_state, const CourtshipStatus& st, const CrosshairSnapshot& snap)
		{
			using S = Courtship::Stage;
			const auto stage = static_cast<S>(st.stage);

			if (stage == S::kEngaged) {
				TextColored(kPink, "Engaged to %s", st.fiance.c_str());
				Spacing();

				// Venue dropdown (+ Remove for custom venues)
				int v = st.plannedVenue;
				std::vector<const char*> names;
				for (const auto& n : st.venues) names.push_back(n.c_str());
				ui::Row("Venue");
				if (Combo("##venue", &v, names.data(), static_cast<int>(names.size()), -1)) {
					Task([v]() { Courtship::Get().SetPlannedVenue(v); });
				}
				ui::Tip("Add custom venues using the Mark Wedding Venue power at a safe spot facing where the altar should be.");
				SameLine();
				if (Button("Preview###preview_venue")) {
					Task([v]() { Courtship::Get().PreviewVenue(v); });
				}
				ui::Tip("Toggle 20-second glowing preview orbs at this venue showing where the officiant, couple, and guest seats will be.");
				if (v > 0 && v < static_cast<int>(st.venues.size())) {
					SameLine();
					if (Button("Remove###rm_venue")) {
						RequestConfirm(a_state, ConfirmKind::kRemoveVenue, 0, st.venues[static_cast<std::size_t>(v)], v);
					}
					ui::Tip("Remove this saved custom venue.");
				}

				DrawOfficiantRow(st, snap);

				DrawGuestsRow(a_state, st);

				Spacing();
				const bool openDebt = Divorce::Get().HasOpenDebt();
				if (openDebt) {
					TextColored(kYellow, "On hold: %s", Divorce::Get().DebtBlockSummary().c_str());
					Spacing();
				}
				BeginDisabled(openDebt);
				if (Button("Arrange the wedding")) Task([]() { Courtship::Get().Arrange(); });
				EndDisabled();
				ui::Tip(openDebt
					? "Settle your unpaid marital annulment with Maramal (or in the Spouses tab) before arranging a wedding."
					: "Same as asking Maramal. The wedding is held from tomorrow and guests start walking there now.");
				SameLine();
				if (Button("Call off...")) {
					RequestConfirm(a_state, ConfirmKind::kCallOff, 0, st.fiance);
				}
				ui::Tip("Call off your engagement.");
			} else {
				// kArranged, kGathering, kCeremony: status first and most prominent
				if (stage == S::kArranged) {
					if (Divorce::Get().HasOpenDebt()) {
						TextColored(kYellow, "Wedding with %s is on hold: %s",
							st.fiance.c_str(), Divorce::Get().DebtBlockSummary().c_str());
					} else {
						const float wait = st.ceremonyDay - GameDaysPassed();
						if (wait > 0.0f) {
							TextColored(kYellow, "Wedding with %s is in %.0f hours or later. Go to the venue then.", st.fiance.c_str(), wait * 24.0f);
						} else {
							TextColored(kYellow, "Today: go to the venue to marry %s.", st.fiance.c_str());
						}
					}
				} else if (stage == S::kGathering) {
					TextColored(kYellow, "Guests gathered: %d of %zu. Step up to the altar to begin the ceremony.",
						st.guestsArrived, st.guests.size());
				} else if (stage == S::kCeremony) {
					TextColored(kYellow, "The ceremony is under way.");
				}
				Spacing();
				ui::Row("Venue");
				TextWrapped("%s", st.venue.c_str());
				if (stage == S::kArranged || stage == S::kGathering) {
					DrawOfficiantRow(st, snap);
				} else {
					ui::Row("Officiant");
					TextWrapped("%s", st.officiant.c_str());
				}
				DrawGuestsRow(a_state, st);
				Spacing();
				if (Button("Call off...")) {
					RequestConfirm(a_state, ConfirmKind::kCallOff, 0, st.fiance);
				}
				ui::Tip("Call off your engagement.");
			}
		}

		void DrawWeddingBody(ViewState& a_state, float a_bgAlpha)
		{
			const auto st = Courtship::Get().Status();
			const auto snap = GetCrosshairSnapshot();
			using S = Courtship::Stage;
			const auto stage = static_cast<S>(st.stage);

			// Keep vanilla-engaged warning visible above planner if both are true
			if (st.vanillaEngaged && !st.fiance.empty() && stage != S::kReception) {
				TextColored(kYellow, "You're engaged the vanilla way: finish that wedding first.");
				Spacing();
			}

			// Top block: only the current step inside a lifted dark card
			PushStyleColor(ImGuiCol_ChildBg, ui::CardBg(a_bgAlpha));
			if (BeginChild("##wedding_card", ImVec2{ 0.0f, 0.0f }, ImGuiChildFlags_Border | ImGuiChildFlags_AutoResizeY, 0)) {
				if (stage == S::kReception) {
					TextColored(kGreen, "Reception at %s", st.venue.c_str());
					TextWrapped("Talk to %s to choose where you'll live, or speak with your guests. Leave the venue or end the reception when ready.",
						st.receptionSpouse.empty() ? "your spouse" : st.receptionSpouse.c_str());
					Spacing();
					if (Button("End reception")) Task([]() { Courtship::Get().EndReception(); });
				} else if (!st.fiance.empty()) {
					DrawPlanner(a_state, st, snap);
				} else {
					DrawNextStep(st);
				}
			}
			EndChild();
			PopStyleColor(1);

			// Always available
			Spacing();
			if (Button("Add Amulet of Mara")) Task([]() { Courtship::Get().AddAmulet(); });
			ui::Tip("Puts one vanilla Amulet of Mara in your inventory.");
			SameLine();
			if (Button("Summon Maramal")) Task([]() { Courtship::Get().SummonMaramal(); });
			ui::Tip("Summons Maramal in front of you.");
			if (!st.maramalFound) {
				TextColored(kRed, "Maramal not found: permission to marry again needs him.");
			}

			// Marriage Candidates (N) - collapsed by default
			Spacing();
			const auto cands = Spouses::Get().MarriageableSnapshot();
			const auto candLabel = fmt::format("Marriage Candidates ({})###candidates", cands.size());
			if (CollapsingHeader(candLabel.c_str(), 0)) {
				auto& c = Config();
				if (!c.marryAnyone) {
					ui::HelpText("Turned off in Settings.");
					SameLine();
					if (Button("Open Settings")) {
						a_state.openTab = kTabSettings;
						a_state.openSection = kSecMarriage;
					}
				} else {
					const bool hasTarget = snap.formID != 0;
					const std::string btnLabel = hasTarget
						? fmt::format("Add {}###add_cand", snap.name)
						: std::string("Add NPC under crosshair###add_cand");
					BeginDisabled(!hasTarget);
					if (Button(btnLabel.c_str())) {
						const RE::FormID id = snap.formID;
						Task([id]() { Spouses::Get().MakeMarriageableByID(id); });
					}
					EndDisabled();
					if (!hasTarget) {
						ui::Tip("Close this menu, look at an NPC, then open it again.");
					} else {
						ui::Tip("Make this NPC a marriage candidate so you can court them with an Amulet of Mara.");
					}

					ui::HelpText(fmt::format("Hotkey: {}", Keys::ToString(c.marryAnyHotkey)).c_str());

					if (!cands.empty()) {
						Spacing();
						const float em = GetFontSize();
						if (BeginTable("##cands", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders, ImVec2{ 0.0f, 0.0f }, 0.0f)) {
							TableSetupColumn("Candidate", ImGuiTableColumnFlags_WidthStretch, 1.0f, 0);
							TableSetupColumn("##rm", ImGuiTableColumnFlags_WidthFixed, em * 5.5f, 0);
							TableHeadersRow();
							for (const auto& [id, name] : cands) {
								TableNextRow(0, 0.0f);
								TableNextColumn();
								TextUnformatted(name.c_str());
								TableNextColumn();
								PushID(static_cast<int>(id));
								if (Button("Remove")) Task([id]() { Spouses::Get().RemoveMarriageable(id); });
								PopID();
							}
							EndTable();
						}
					}
				}
			}
		}

		// ---- Settings tab -------------------------------------------------
		void DrawSettings(ViewState& a_state)
		{
			auto& c = Config();
			const float em = GetFontSize();
			const float indentW = em * 1.25f;

			// 6.1 Marriage
			if (a_state.openSection == kSecMarriage) {
				SetNextItemOpen(true, ImGuiCond_Always);
				a_state.openSection = -1;
			}
			if (CollapsingHeader("Marriage###sec_marriage", 0)) {
				const char* ranks[] = { "Acquaintance", "Friend", "Confidant", "Ally", "Lover" };
				ui::Row("Spouse relationship rank");
				if (Combo("##spouse_rank", &c.spouseRelationshipRank, ranks, 5, -1)) SettingsChanged();
				ui::Tip("Relationship rank given when you marry someone. Higher ranks unlock warmer dialogue.");

				Check("Protect spouses", &c.protectSpouses, "Only you can kill them, like vanilla spouses.");
				Check("Lover's Comfort from any spouse", &c.loversComfort, "Sleeping near any spouse grants Lover's Comfort.");
				Check("Spouses take off the Amulet of Mara", &c.removeMaraAmuletFromSpouses,
					"For JaySerpa's Amulets of Mara: married spouses stop wearing the amulet.");

				const char* dranks[] = { "Archnemesis", "Enemy", "Foe", "Rival", "Acquaintance", "Friend" };
				int dr = std::clamp(c.divorceRelationshipRank + 4, 0, 5);
				ui::Row("Relationship after divorce");
				if (Combo("##divorce_rank", &dr, dranks, 6, -1)) {
					c.divorceRelationshipRank = dr - 4;
					SettingsChanged();
				}
				ui::Tip("Relationship rank assigned after a divorce.");

				Check("Can be courted again after divorce", &c.divorceKeepMarriageable,
					"Keep divorced spouses eligible for courtship. Turn off to prevent re-courting them.");

				Check("Divorce penalties (annulment & thugs)", &c.divorcePenalties,
					"Optional: a courier delivers an annulment notice ~1 day after divorce for the settlement locked when the wedding was arranged. "
					"Pay immediately (or settle with Maramal / F8 within 3 days if short on gold), or refuse to face wilderness thugs and permanent ex-spouse lockout.");
				if (c.divorcePenalties) {
					Indent(indentW);
					ui::Row("Wilderness thug frequency (hours)");
					if (SliderFloat("##divorce_thug_hours", &c.divorceThugIntervalHours, 6.0f, 168.0f, "%.0f h", 0)) SettingsChanged();
					ui::Tip("In-game hours between periodic wilderness hired-thug ambushes after defaulting on an annulment.");
					Unindent(indentW);
				}

				Check("Allow making any NPC a candidate", &c.marryAnyone,
					"Lets you mark adult NPCs as marriage candidates via the Wedding tab or hotkey.");
				if (c.marryAnyone) {
					Indent(indentW);
					Check("Raise them to Friend if needed", &c.marryAnyoneRaiseToFriend,
						"Raises marked candidates to at least Friend. Most courtship dialogue needs Friend rank.");
					Unindent(indentW);
				}
			}

			// 6.2 Home Life
			if (a_state.openSection == kSecHomeLife) {
				SetNextItemOpen(true, ImGuiCond_Always);
				a_state.openSection = -1;
			}
			if (CollapsingHeader("Home Life###sec_homelife", 0)) {
				Check("Only list houses I have a key for", &c.onlyOwnedHouses,
					"Hides player houses you lack a key for. Hearthfire houses are always listed when Hearthfire is loaded.");
				Check("Last chosen home wins (Slop Follower Framework)", &c.homeLastChoiceWithSFF,
					"On: whichever home you set last wins (SFF UI still shows its own label). "
					"Off: SFF's home always wins while dismissed; use 'Send to marriage home' to override.");

				Check("Store earnings", &c.income, "Each spouse earns gold you can collect via the vanilla store line.");
				if (c.income) {
					Indent(indentW);
					ui::Row("Gold per day");
					if (SliderInt("##gold_per_day", &c.incomePerDay, 0, 500, "%d", 0)) SettingsChanged();
					ui::Row("Saved up for at most (days)");
					if (SliderInt("##income_max_days", &c.incomeMaxDays, 0, 120, "%d", 0)) SettingsChanged();
					ui::Tip("0 means no cap on accumulated gold.");
					Check("Only while living in one of your houses", &c.incomeOnlyInPlayerHouse,
						"Spouses only earn store income while assigned to a player house.");
					Unindent(indentW);
				}

				Check("Home-cooked meals", &c.meals, "Spouses can prepare a home-cooked meal for you.");
				if (c.meals) {
					Indent(indentW);
					ui::Row("Hours between meals");
					if (SliderFloat("##meal_hours", &c.mealCooldownHours, 1.0f, 72.0f, "%.0f", 0)) SettingsChanged();
					Unindent(indentW);
				}
			}

			// 6.3 Wedding Guests
			if (a_state.openSection == kSecGuests) {
				SetNextItemOpen(true, ImGuiCond_Always);
				a_state.openSection = -1;
			}
			const auto guestHeader = c.guestMaxCount > 0
				? fmt::format("Wedding Guests (max {})###guests", c.guestMaxCount)
				: (c.guestLimitToSeats ? std::string("Wedding Guests (seats)###guests") : std::string("Wedding Guests (no limit)###guests"));
			if (CollapsingHeader(guestHeader.c_str(), 0)) {
				// Confirmed in Guests.cpp: c.guests controls Dinya Balu, Briehl, and friends from each side only.
				Check("Invite friends", &c.guests,
					"Invites Dinya Balu, Briehl, your friends, and your fiance's friends. Other guest groups below are independent.");
				if (c.guests) {
					Indent(indentW);
					ui::Row("Friends from each side");
					if (SliderInt("##friends_per_side", &c.guestFriendsPerSide, 0, 10, "%d", 0)) SettingsChanged();
					ui::Tip("Vanilla invites 3. Highest relationship ranks come first.");
					Unindent(indentW);
				}

				Check("Your other spouses", &c.guestSpouses, "Invites your existing spouses to the wedding.");
				Check("Followers and housecarls", &c.guestFollowers,
					"Invites current followers (including Slop Follower Framework) and assigned housecarls.");
				Check("Fiance's family", &c.guestFamily,
					"Invites relatives from the game's relationship data (parents, children, siblings, in-laws).");
				Check("Guild and faction members", &c.guestFactions,
					"Invites members of guilds and factions you belong to or stand well with (leaders first).");
				if (c.guestFactions) {
					Indent(indentW);
					ui::Row("From each faction");
					if (SliderInt("##faction_each", &c.guestFactionEach, 0, 10, "%d", 0)) SettingsChanged();
					Unindent(indentW);
				}
				Check("Jarls and stewards where you are thane", &c.guestJarls,
					"Invites the jarl and steward of every hold where you are thane.");

				// 3-state Guest limit dropdown
				if (c.guestMaxCount > 0) a_state.lastFixedGuestMax = std::clamp(c.guestMaxCount, 1, 46);
				int limitMode = c.guestMaxCount > 0 ? 2 : (c.guestLimitToSeats ? 1 : 0);
				const char* limitItems[] = { "No limit", "Number of seats", "Fixed number" };
				ui::Row("Guest limit");
				if (Combo("##guest_limit_mode", &limitMode, limitItems, 3, -1)) {
					if (limitMode == 0) {
						c.guestMaxCount = 0;
						c.guestLimitToSeats = false;
					} else if (limitMode == 1) {
						c.guestMaxCount = 0;
						c.guestLimitToSeats = true;
					} else {
						c.guestMaxCount = std::clamp(a_state.lastFixedGuestMax, 1, 46);
					}
					SettingsChanged();
				}
				ui::Tip("Caps total wedding guests across all enabled groups. Overflow guests without a chair sit on the ground.");

				if (limitMode == 2) {
					Indent(indentW);
					ui::Row("Maximum guests");
					if (SliderInt("##guest_max_fixed", &c.guestMaxCount, 1, 46, "%d", 0)) {
						a_state.lastFixedGuestMax = c.guestMaxCount;
						SettingsChanged();
					}
					Unindent(indentW);
				}

				const char* followerBehaviorItems[] = { "Off (normal AI)", "Sit as guests", "Wait outside / at a distance" };
				int fb = std::clamp(c.weddingFollowerBehavior, 0, 2);
				ui::Row("Active followers");
				if (Combo("##wedding_follower_behavior", &fb, followerBehaviorItems, 3, -1)) {
					c.weddingFollowerBehavior = fb;
					SettingsChanged();
				}
				ui::Tip("Controls active followers (including Slop Follower Framework) during a wedding so they sit with guests or wait outside instead of crowding the altar.");
			}

			// 6.4 Interface & Hotkeys
			if (a_state.openSection == kSecInterface) {
				SetNextItemOpen(true, ImGuiCond_Always);
				a_state.openSection = -1;
			}
			if (CollapsingHeader("Interface & Hotkeys###sec_interface", 0)) {
				Check("Notifications", &c.notifications, "Show on-screen notifications for marriage events and actions.");
				ui::Row("Window opacity");
				if (SliderFloat("##win_opacity", &c.windowOpacity, 0.2f, 1.0f, "%.2f", 0)) SettingsChanged();
				ui::Tip("Controls background opacity of the floating F8 window only.");

				Spacing();
				if (BeginTable("##keybinds", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg, ImVec2{ 0.0f, 0.0f }, 0.0f)) {
					TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 1.6f, 0);
					TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 1.0f, 0);
					TableSetupColumn("Controls", ImGuiTableColumnFlags_WidthFixed, em * 8.0f, 0);
					DrawKeyBindRow("Open this window", &c.menuHotkey);
					DrawKeyBindRow("Make crosshair NPC marriageable", &c.marryAnyHotkey);
					EndTable();
				}
			}
		}

		// ---- Tools tab ----------------------------------------------------
		void DrawTools(ViewState& a_state)
		{
			const auto st = Courtship::Get().Status();
			const auto snap = GetCrosshairSnapshot();
			const auto& f = Forms::Get();
			const float em = GetFontSize();

			// 8.1 Requirements & Load Order
			SeparatorText("Requirements");
			std::string okList;
			auto addOk = [&](const char* name) {
				if (!okList.empty()) okList += ", ";
				okList += name;
			};
			if (f.pluginLoaded) addOk("SlopMultipleMarriages.esp");
			if (st.papyrusUtil) addOk("PapyrusUtil");
			if (f.hearthFires) addOk("Hearthfire (optional)");
			if (f.sffManaged) addOk("Slop Follower Framework");
			if (!okList.empty()) {
				TextColored(kGreen, "OK: %s", okList.c_str());
			}
			if (!f.pluginLoaded) {
				TextColored(kRed, "MISSING: SlopMultipleMarriages.esp - enable it in your load order (dialogue and spouse factions).");
			}
			if (f.pluginLoaded && !f.missingOwnForms.empty()) {
				TextColored(kRed, "WARNING: %zu record(s) failed to resolve in SlopMultipleMarriages.esp (check ESP version / load order):", f.missingOwnForms.size());
				Indent(em * 1.0f);
				for (const auto& name : f.missingOwnForms) {
					TextColored(kYellow, "- %s", name.c_str());
				}
				Unindent(em * 1.0f);
			}
			if (!st.papyrusUtil) {
				TextColored(kRed, "MISSING: PapyrusUtil - needed to send spouses to a house.");
			}
			if (!f.hearthFires) {
				ui::HelpText("Optional: Hearthfire not loaded (Lakeview, Windstad, and Heljarchen unavailable).");
			}
			if (f.sffManaged) {
				if (Config().homeLastChoiceWithSFF) {
					TextColored(kGreen, "SFF home priority: last choice wins.");
				} else {
					ui::HelpText("SFF home priority: SFF's home wins while dismissed.");
				}
			}

			Spacing();
			SeparatorText("Load order");
			const auto& list = Compat::Findings();
			if (list.empty()) {
				TextColored(kGreen, "No other plugins touch the marriage quests or factions.");
			} else {
				if (BeginTable("##compat", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders, ImVec2{ 0.0f, 0.0f }, 0.0f)) {
					TableSetupColumn("Plugin", ImGuiTableColumnFlags_WidthStretch, 1.0f, 0);
					TableSetupColumn("Severity", ImGuiTableColumnFlags_WidthFixed, em * 5.5f, 0);
					TableSetupColumn("Note", ImGuiTableColumnFlags_WidthStretch, 1.6f, 0);
					TableHeadersRow();
					for (const auto& x : list) {
						const ImVec4 col = x.severity >= 2 ? kRed : (x.severity == 1 ? kYellow : kGrey);
						const char* sev = x.severity >= 2 ? "Conflict" : (x.severity == 1 ? "Check" : "Info");
						TableNextRow(0, 0.0f);
						TableNextColumn();
						TextColored(col, "%s", x.plugin.c_str());
						TableNextColumn();
						TextColored(col, "%s", sev);
						TableNextColumn();
						TextWrapped("%s", x.what.c_str());
					}
					EndTable();
				}
			}

			// 8.2 Recovery (closed by default)
			Spacing();
			if (CollapsingHeader("Recovery###sec_recovery", 0)) {
				const bool hasTarget = snap.formID != 0;
				const std::string markLabel = hasTarget
					? fmt::format("Mark {} as spouse###mark_spouse", snap.name)
					: std::string("Mark NPC under crosshair as spouse###mark_spouse");
				BeginDisabled(!hasTarget);
				if (Button(markLabel.c_str())) {
					const RE::FormID id = snap.formID;
					Task([id]() { Spouses::Get().MarkAsSpouse(id); });
				}
				EndDisabled();
				if (!hasTarget) {
					ui::Tip("Close this menu, look at an NPC, then open it again.");
				} else {
					ui::Tip("For a spouse the mod missed (e.g., married by another mod or a broken save).");
				}

				if (Button("Release all spouses and engagements...")) {
					RequestConfirm(a_state, ConfirmKind::kReleaseAll);
				}
				ui::Tip("Ends every marriage and engagement without relationship penalties and resets the vanilla quests.");

				Spacing();
				ui::HelpText(fmt::format("Vanilla spouse: {}", st.finSpouse.empty() ? "none" : st.finSpouse).c_str());
				if (Button("Reset the vanilla marriage...")) {
					RequestConfirm(a_state, ConfirmKind::kResetVanilla);
				}
				ui::Tip("Resets the vanilla marriage quests so your next marriage uses the vanilla flow.");
			}

			// 8.3 Before Uninstalling (closed by default, only when spouses exist)
			const auto spouses = Spouses::Get().Snapshot();
			if (!spouses.empty() && CollapsingHeader("Before Uninstalling###sec_uninstall", 0)) {
				int pick = 0;
				std::vector<const char*> names;
				for (std::size_t i = 0; i < spouses.size(); ++i) {
					names.push_back(spouses[i].name.c_str());
					if (spouses[i].refID == a_state.handbackSpouse) pick = static_cast<int>(i);
				}
				a_state.handbackSpouse = spouses[static_cast<std::size_t>(pick)].refID;

				ui::Row("Spouse");
				if (Combo("##handback", &pick, names.data(), static_cast<int>(names.size()), -1)) {
					a_state.handbackSpouse = spouses[static_cast<std::size_t>(pick)].refID;
				}
				ui::Tip("The vanilla marriage quest holds only one spouse after uninstall.");
				SameLine();
				if (Button("Hand to vanilla marriage...")) {
					const auto& sp = spouses[static_cast<std::size_t>(pick)];
					RequestConfirm(a_state, ConfirmKind::kHandToVanilla, sp.refID, sp.name);
				}
			}
		}

		// ---- Shared confirmation modal ------------------------------------
		void DrawConfirmModal(ViewState& a_state)
		{
			auto& req = a_state.confirm;
			if (req.openPending) {
				req.openPending = false;
				OpenPopup("###mm_confirm", 0);
			}
			if (req.kind == ConfirmKind::kNone) return;

			std::string title;
			switch (req.kind) {
			case ConfirmKind::kDivorce:
				title = fmt::format("Divorce {}?###mm_confirm", req.targetName);
				break;
			case ConfirmKind::kReleaseAll:
				title = "Release all spouses and engagements?###mm_confirm";
				break;
			case ConfirmKind::kResetVanilla:
				title = "Reset the vanilla marriage?###mm_confirm";
				break;
			case ConfirmKind::kCallOff:
				title = req.targetName.empty()
					? std::string("Call off the engagement?###mm_confirm")
					: fmt::format("Call off engagement to {}?###mm_confirm", req.targetName);
				break;
			case ConfirmKind::kHandToVanilla:
				title = fmt::format("Hand {} to vanilla marriage?###mm_confirm", req.targetName);
				break;
			case ConfirmKind::kRemoveVenue:
				title = fmt::format("Remove venue \"{}\"?###mm_confirm", req.targetName);
				break;
			default:
				title = "Confirm###mm_confirm";
				break;
			}

			const float em = GetFontSize();
			auto* vp = GetMainViewport();
			if (vp) {
				SetNextWindowPos(ImVec2{ vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f }, ImGuiCond_Appearing, ImVec2{ 0.5f, 0.5f });
				const float w = std::clamp(vp->Size.x * 0.45f, em * 18.0f, em * 34.0f);
				SetNextWindowSize(ImVec2{ w, 0.0f }, ImGuiCond_Appearing);
			}

			bool modalOpen = true;
			if (BeginPopupModal(title.c_str(), &modalOpen, ImGuiWindowFlags_AlwaysAutoResize)) {
				const auto& c = Config();
				auto closeAndClear = [&]() {
					if (req.kind == ConfirmKind::kReleaseAll) {
						g_activeReleaseGen.store(0);
						Task([]() { Spouses::Get().CancelRelease(); });
					}
					req = {};
					CloseCurrentPopup();
				};

				switch (req.kind) {
				case ConfirmKind::kDivorce: {
					const char* rankStr = DivorceRankName(c.divorceRelationshipRank);
					TextWrapped("This ends your marriage with %s. Their relationship becomes %s, and they %s be courted again later.",
						req.targetName.c_str(), rankStr, c.divorceKeepMarriageable ? "can" : "cannot");
					if (c.divorcePenalties) {
						Spacing();
						if (req.divorcePenaltyLocked) {
							TextColored(kYellow, "Divorce penalties are enabled: a courier will deliver an annulment claim for %d gold (locked when the wedding was arranged).",
								req.divorcePenalty);
						} else {
							TextColored(kYellow, "Divorce penalties are enabled: a courier will deliver an annulment claim for %d gold.",
								req.divorcePenalty);
						}
					}
					Spacing();
					const RE::FormID targetID = req.targetID;
					if (Button("Divorce")) {
						Task([targetID]() {
							if (Spouses::Get().IsSpouse(targetID)) {
								Spouses::Get().Divorce(targetID);
							}
						});
						closeAndClear();
					}
					SameLine();
					if (Button("Cancel")) closeAndClear();
					SetItemDefaultFocus();
					break;
				}
				case ConfirmKind::kReleaseAll: {
					const auto pending = (g_activeReleaseGen.load() == req.releaseGen)
						? Spouses::Get().PendingRelease()
						: std::nullopt;
					if (!pending) {
						TextColored(kYellow, "Checking...");
						Spacing();
						BeginDisabled(true);
						Button("Release all");
						EndDisabled();
						SameLine();
						if (Button("Cancel")) closeAndClear();
						SetItemDefaultFocus();
					} else if (pending->empty()) {
						TextWrapped("No spouses or engagements were found. Closing cancels without making changes.");
						Spacing();
						if (Button("Close")) closeAndClear();
						SetItemDefaultFocus();
					} else {
						TextColored(kRed, "Release these %zu? Relationship ranks stay as they are.", pending->size());
						Spacing();
						for (const auto& n : *pending) {
							TextWrapped("- %s", n.c_str());
						}
						Spacing();
						if (Button("Release all")) {
							g_activeReleaseGen.store(0);
							Task([]() { Spouses::Get().ReleaseAll(); });
							req = {};
							CloseCurrentPopup();
						}
						SameLine();
						if (Button("Cancel")) closeAndClear();
						SetItemDefaultFocus();
					}
					break;
				}
				case ConfirmKind::kResetVanilla: {
					TextWrapped("Resets the vanilla courtship, wedding, and spouse quests so your next marriage uses the normal vanilla flow. "
					            "An existing vanilla spouse stays married through this mod.");
					Spacing();
					if (Button("Reset")) {
						Task([]() { Courtship::Get().ResetVanillaMarriage(); });
						closeAndClear();
					}
					SameLine();
					if (Button("Cancel")) closeAndClear();
					SetItemDefaultFocus();
					break;
				}
				case ConfirmKind::kCallOff: {
					TextWrapped("Ends your engagement to %s and cancels any arranged ceremony and guest travel.",
						req.targetName.empty() ? "your fiance" : req.targetName.c_str());
					Spacing();
					if (Button("Call off")) {
						Task([]() { Courtship::Get().ClearEngagement(true); });
						closeAndClear();
					}
					SameLine();
					if (Button("Cancel")) closeAndClear();
					SetItemDefaultFocus();
					break;
				}
				case ConfirmKind::kHandToVanilla: {
					TextWrapped("Hands %s over to the vanilla marriage quest before uninstalling. "
					            "Other spouses will remain married in name only without this mod.", req.targetName.c_str());
					Spacing();
					const RE::FormID targetID = req.targetID;
					if (Button("Hand over")) {
						Task([targetID]() {
							if (Spouses::Get().IsSpouse(targetID)) {
								Spouses::Get().HandToVanilla(targetID);
							}
						});
						closeAndClear();
					}
					SameLine();
					if (Button("Cancel")) closeAndClear();
					SetItemDefaultFocus();
					break;
				}
				case ConfirmKind::kRemoveVenue: {
					TextWrapped("Removes the saved custom venue \"%s\". This cannot be undone.", req.targetName.c_str());
					Spacing();
					const int idx = req.venueIndex;
					const std::string expectedName = req.targetName;
					if (Button("Remove")) {
						Task([idx, expectedName]() {
							const auto cur = Courtship::Get().Status();
							if (idx > 0 && idx < static_cast<int>(cur.venues.size()) &&
								cur.venues[static_cast<std::size_t>(idx)] == expectedName) {
								Courtship::Get().ForgetVenue(idx);
							}
						});
						closeAndClear();
					}
					SameLine();
					if (Button("Cancel")) closeAndClear();
					SetItemDefaultFocus();
					break;
				}
				default:
					closeAndClear();
					break;
				}

				if (!modalOpen && req.kind != ConfirmKind::kNone) {
					closeAndClear();
				}
				EndPopup();
			} else if (req.kind != ConfirmKind::kNone && !req.openPending) {
				// Modal closed externally (e.g. Escape)
				if (req.kind == ConfirmKind::kReleaseAll) {
					g_activeReleaseGen.store(0);
					Task([]() { Spouses::Get().CancelRelease(); });
				}
				req = {};
			}
		}

		// ---- Shared Content -----------------------------------------------
		void DrawContent(ViewState& a_state, float a_bgAlpha)
		{
			g_lastUiFrameMs.store(NowMs());
			if (auto* io = GetIO()) {
				g_wantTextInput.store(io->WantTextInput);
			}
			PollBinder();

			const auto st = Courtship::Get().Status();
			const auto& f = Forms::Get();
			const auto conflictCount = std::ranges::count_if(Compat::Findings(), [](const Compat::Finding& x) { return x.severity >= 2; });
			const bool missingOwnRecords = f.pluginLoaded && !f.missingOwnForms.empty();
			const bool missingRequired = !f.pluginLoaded || !st.papyrusUtil;

			if (!a_state.autoTabChecked) {
				a_state.autoTabChecked = true;
				if (missingRequired || missingOwnRecords || conflictCount > 0) {
					a_state.openTab = kTabTools;
				}
			}

			// Required-item / missing own-records warning banner above tab bar on every tab
			if (missingRequired) {
				std::string missing;
				if (!f.pluginLoaded) missing += "SlopMultipleMarriages.esp";
				if (!st.papyrusUtil) {
					if (!missing.empty()) missing += ", ";
					missing += "PapyrusUtil";
				}
				TextColored(kRed, "Missing: %s", missing.c_str());
				SameLine();
				if (SmallButton("Show")) {
					a_state.openTab = kTabTools;
				}
				Spacing();
			}
			if (missingOwnRecords) {
				TextColored(kRed, "Warning: %zu plugin record(s) failed to load from SlopMultipleMarriages.esp", f.missingOwnForms.size());
				SameLine();
				if (SmallButton("Details##missing_own")) {
					a_state.openTab = kTabTools;
				}
				Spacing();
			}

			auto tabFlags = [&](int idx) -> ImGuiTabItemFlags {
				return (a_state.openTab == idx) ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
			};

			if (BeginTabBar("##mmtabs", 0)) {
				const auto spousesCount = Spouses::Get().Count();
				const auto spouseTabLabel = fmt::format("Spouses ({})###spouses", spousesCount);
				if (BeginTabItem(spouseTabLabel.c_str(), nullptr, tabFlags(kTabSpouses))) {
					if (a_state.openTab == kTabSpouses) a_state.openTab = -1;
					DrawSpouses(a_state, a_bgAlpha);
					EndTabItem();
				}

				if (BeginTabItem("Wedding###wedding", nullptr, tabFlags(kTabWedding))) {
					if (a_state.openTab == kTabWedding) a_state.openTab = -1;
					DrawWeddingBody(a_state, a_bgAlpha);
					EndTabItem();
				}

				if (BeginTabItem("Settings###settings", nullptr, tabFlags(kTabSettings))) {
					if (a_state.openTab == kTabSettings) a_state.openTab = -1;
					DrawSettings(a_state);
					EndTabItem();
				}

				const auto toolsLabel = conflictCount > 0
					? fmt::format("Tools ({})###tools", conflictCount)
					: std::string("Tools###tools");
				if (BeginTabItem(toolsLabel.c_str(), nullptr, tabFlags(kTabTools))) {
					if (a_state.openTab == kTabTools) a_state.openTab = -1;
					DrawTools(a_state);
					EndTabItem();
				}

				EndTabBar();
			}

			DrawConfirmModal(a_state);
		}

		void __stdcall RenderSection()
		{
			const auto now = std::chrono::steady_clock::now();
			if (now - g_lastSectionFrame > std::chrono::milliseconds(250)) {
				RequestCrosshairSnapshot();
			}
			g_lastSectionFrame = now;

			constexpr float kSectionAlpha = 0.94f;
			ui::ScopedSlopDarkTheme theme(kSectionAlpha);
			if (BeginChild("##smm_canvas", ImVec2{ 0.0f, 0.0f }, 0, 0)) {
				DrawContent(g_sectionState, kSectionAlpha);
			}
			EndChild();
		}

		void __stdcall RenderWindow()
		{
			auto* vp = GetMainViewport();
			SetNextWindowPos(ImVec2{ vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f }, ImGuiCond_FirstUseEver, ImVec2{ 0.5f, 0.5f });
			SetNextWindowSize(ImVec2{ vp->Size.x * 0.5f, vp->Size.y * 0.6f }, ImGuiCond_FirstUseEver);
			bool open = true;
			{
				const float alpha = Config().windowOpacity;
				ui::ScopedSlopDarkTheme theme(alpha);
				if (Begin("Slop Multiple Marriages##MM", &open, ImGuiWindowFlags_NoCollapse)) {
					DrawContent(g_windowState, alpha);
				}
				End();
			}
			if (!open && g_window) {
				Close();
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

	bool IsBinding()
	{
		if (!g_isBinding.load()) return false;
		if (NowMs() - g_lastUiFrameMs.load() > 250) {
			g_bindCancelled.store(true);
			g_isBinding.store(false);
			return false;
		}
		return true;
	}

	bool IsTyping()
	{
		if (!g_wantTextInput.load()) return false;
		if (NowMs() - g_lastUiFrameMs.load() > 250) {
			g_wantTextInput.store(false);
			return false;
		}
		return true;
	}

	void ClearCrosshairSnapshot()
	{
		std::scoped_lock l(g_crosshairLock);
		g_crosshairSnapshot = {};
	}

	void Toggle()
	{
		if (g_window) {
			g_window->IsOpen = !g_window->IsOpen;
			if (g_window->IsOpen) {
				RequestCrosshairSnapshot();
			} else {
				g_bind = {};
				g_isBinding.store(false);
				g_wantTextInput.store(false);
				g_windowState.confirm = {};
				g_activeReleaseGen.store(0);
				ClearCrosshairSnapshot();
			}
		}
	}

	void Close()
	{
		if (g_window) {
			g_window->IsOpen = false;
			g_bind = {};
			g_isBinding.store(false);
			g_wantTextInput.store(false);
			g_windowState.confirm = {};
			g_activeReleaseGen.store(0);
			ClearCrosshairSnapshot();
		}
	}
}
