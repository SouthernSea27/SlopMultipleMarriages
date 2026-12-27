#include "Events.h"
#include "Config.h"
#include "Forms.h"
#include "Courtship.h"
#include "Divorce.h"
#include "Spouses.h"
#include "UI.h"


namespace MM::Events
{
	namespace
	{
		void Task(std::function<void()> a_fn) { SKSE::GetTaskInterface()->AddTask(std::move(a_fn)); }

		// One action per spoken line transition.
		// - g_lastFiredKey guards currentTopicInfo against firing repeatedly while the same line stays active
		//   (or immediately after it was claimed as lastTopicInfo), while still allowing Solitude -> Whiterun -> Solitude.
		// - g_claimedInConvo guards lastTopicInfo so a previously handled line reported later as lastTopicInfo is never doubled.
		std::mutex                            g_claimLock;
		std::unordered_set<std::uint64_t>     g_claimedInConvo;
		std::uint64_t                         g_lastFiredKey{ 0 };
		RE::FormID                            g_openLastSpeaker{ 0 };
		RE::FormID                            g_openLastInfo{ 0 };
		std::atomic<bool>                     g_dialogueOpen{ false };

		std::uint64_t LineKey(RE::FormID a_speaker, RE::FormID a_info)
		{
			return (static_cast<std::uint64_t>(a_speaker) << 32) | a_info;
		}

		bool ClaimCurrent(RE::FormID a_speaker, RE::FormID a_info)
		{
			std::scoped_lock l(g_claimLock);
			const auto key = LineKey(a_speaker, a_info);
			if (key == g_lastFiredKey) return false;
			g_lastFiredKey = key;
			g_claimedInConvo.insert(key);
			return true;
		}

		bool ClaimLast(RE::FormID a_speaker, RE::FormID a_info, bool a_hasOtherCurrent)
		{
			std::scoped_lock l(g_claimLock);
			const auto key = LineKey(a_speaker, a_info);
			if (!g_claimedInConvo.insert(key).second) return false;
			if (!a_hasOtherCurrent) g_lastFiredKey = key;
			return true;
		}

		// Game thread only: inspect MenuTopicManager for this mod's dialogue lines.
		// Check both currentTopicInfo and lastTopicInfo on every poll (and on close) so
		// skipped lines (including non-Goodbye lines like FIN_Cooking/FIN_Store and Goodbye
		// lines like SMMCourtYes/No, SMMVowsYes/No, SMMSpWed*) are never dropped between ticks.
		void PollDialogue(bool a_closing = false)
		{
			auto* mtm = RE::MenuTopicManager::GetSingleton();
			if (!mtm) return;
			if (!a_closing) {
				auto* ui = RE::UI::GetSingleton();
				if (!ui || !ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) return;
			}
			auto check = [](RE::TESObjectREFR* a_ref, RE::TESTopicInfo* a_info, bool a_isLast, bool a_hasOtherCurrent) -> bool {
				if (!a_info || !Forms::IsOwnForm(a_info->GetFormID())) return false;
				auto* speaker = a_ref ? a_ref->As<RE::Actor>() : nullptr;
				if (!speaker) return false;
				const auto ref = speaker->GetFormID();
				const auto id = a_info->GetFormID();
				const bool claimed = a_isLast ? ClaimLast(ref, id, a_hasOtherCurrent) : ClaimCurrent(ref, id);
				if (!claimed) return true;
				Courtship::Get().OnInfo(speaker, Forms::LocalID(id));
				return true;
			};
			auto curSp = mtm->speaker.get();
			const RE::FormID curSpID = curSp ? curSp->GetFormID() : 0;
			const RE::FormID curInfoID = mtm->currentTopicInfo ? mtm->currentTopicInfo->GetFormID() : 0;
			check(curSp.get(), mtm->currentTopicInfo, false, false);

			auto lastSp = mtm->lastSpeaker.get();
			const RE::FormID lastSpID = lastSp ? lastSp->GetFormID() : 0;
			const RE::FormID lastInfoID = mtm->lastTopicInfo ? mtm->lastTopicInfo->GetFormID() : 0;
			bool lastChanged = false;
			{
				std::scoped_lock l(g_claimLock);
				if (lastSpID != g_openLastSpeaker || lastInfoID != g_openLastInfo) {
					g_openLastSpeaker = lastSpID;
					g_openLastInfo = lastInfoID;
					lastChanged = true;
				}
			}
			if (lastChanged) {
				const bool hasOtherCurrent = curInfoID != 0 && LineKey(curSpID, curInfoID) != LineKey(lastSpID, lastInfoID);
				check(lastSp.get(), mtm->lastTopicInfo, true, hasOtherCurrent);
			}
		}

		class MenuOpenCloseSink : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (a_event && a_event->menuName == RE::DialogueMenu::MENU_NAME) {
					if (a_event->opening) {
						RE::FormID openSp = 0;
						RE::FormID openInfo = 0;
						if (auto* mtm = RE::MenuTopicManager::GetSingleton()) {
							auto lastSp = mtm->lastSpeaker.get();
							openSp = lastSp ? lastSp->GetFormID() : 0;
							openInfo = mtm->lastTopicInfo ? mtm->lastTopicInfo->GetFormID() : 0;
						}
						{
							std::scoped_lock l(g_claimLock);
							g_openLastSpeaker = openSp;
							g_openLastInfo = openInfo;
							g_claimedInConvo.clear();
							g_lastFiredKey = 0;
						}
						g_dialogueOpen.store(true, std::memory_order_relaxed);
					} else {
						g_dialogueOpen.store(false, std::memory_order_relaxed);
						Task([]() {
							PollDialogue(true);
						});
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		class SpellCastSink : public RE::BSTEventSink<RE::TESSpellCastEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESSpellCastEvent* a_event, RE::BSTEventSource<RE::TESSpellCastEvent>*) override
			{
				if (a_event && a_event->object && a_event->object->IsPlayerRef()) {
					const auto spell = a_event->spell;
					Task([spell]() { Courtship::Get().OnSpellCast(spell); });
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		class DeathSink : public RE::BSTEventSink<RE::TESDeathEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent* a_event, RE::BSTEventSource<RE::TESDeathEvent>*) override
			{
				if (a_event && a_event->dead && a_event->actorDying) {
					if (auto* a = a_event->actorDying->As<RE::Actor>()) {
						const auto ref = a->GetFormID();
						if (Spouses::Get().IsSpouse(ref)) {
							Task([ref]() { Spouses::Get().OnDeath(RE::TESForm::LookupByID<RE::Actor>(ref)); });
						}
						if (Divorce::Get().HasDebtFor(ref)) {
							const auto killerRef = a_event->actorKiller ? a_event->actorKiller->GetFormID() : 0;
							Task([ref, killerRef]() {
								Divorce::Get().OnActorDeath(
									RE::TESForm::LookupByID<RE::Actor>(ref),
									killerRef ? RE::TESForm::LookupByID<RE::Actor>(killerRef) : nullptr);
							});
						}
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		class ContainerChangedSink : public RE::BSTEventSink<RE::TESContainerChangedEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* a_event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
			{
				if (a_event && a_event->newContainer == 0x14 && a_event->itemCount > 0) {
					if (auto* note = Forms::Get().annulmentNote; note && a_event->baseObj == note->GetFormID()) {
						Task([]() { Divorce::Get().OnCourierNoteReceived(); });
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		class SleepSink : public RE::BSTEventSink<RE::TESSleepStopEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESSleepStopEvent* a_event, RE::BSTEventSource<RE::TESSleepStopEvent>*) override
			{
				if (a_event && !a_event->interrupted) {
					Task([]() { Spouses::Get().OnSleepStop(); });
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		// DirectInput / SKSE scancodes: F1 (0x3B)..F10 (0x44), F11 (0x57), F12 (0x58).
		constexpr bool IsFunctionKeyScancode(std::uint32_t a_code) noexcept
		{
			return (a_code >= 0x3B && a_code <= 0x44) || a_code == 0x57 || a_code == 0x58;
		}

		class InputSink : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_events, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				if (!a_events) return RE::BSEventNotifyControl::kContinue;
				for (auto* e = *a_events; e; e = e->next) {
					if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton || e->GetDevice() != RE::INPUT_DEVICE::kKeyboard) continue;
					auto* b = e->AsButtonEvent();
					if (!b) continue;
					const auto key = b->GetIDCode();
					Keys::OnButton(key, b->IsPressed());
					if (!b->IsDown() || UI::IsBinding()) continue;
					if (UI::IsTyping() && !IsFunctionKeyScancode(key)) continue;

					auto* ui = RE::UI::GetSingleton();
					if (!ui || ui->IsMenuOpen(RE::Console::MENU_NAME) || ui->IsMenuOpen(RE::MainMenu::MENU_NAME) ||
						ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
						continue;
					}
					const auto& cfg = Config();
					const bool menuCombo = cfg.menuHotkey.modifier && Keys::Matches(cfg.menuHotkey, key);
					const bool marryCombo = cfg.marryAnyHotkey.modifier && Keys::Matches(cfg.marryAnyHotkey, key);
					const bool menuHit = menuCombo || (!marryCombo && !cfg.menuHotkey.modifier && Keys::Matches(cfg.menuHotkey, key));
					const bool marryHit = marryCombo || (!menuCombo && !cfg.marryAnyHotkey.modifier && Keys::Matches(cfg.marryAnyHotkey, key));
					if (menuHit) {
						UI::Toggle();
					} else if (marryHit && !ui->GameIsPaused()) {
						Task([]() { Spouses::Get().MarkCrosshairTarget(); });
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void StartDialoguePoller()
	{
		static std::once_flag once;
		std::call_once(once, []() {
			std::thread([]() {
				while (true) {
					std::this_thread::sleep_for(50ms);
					if (g_dialogueOpen.load(std::memory_order_relaxed)) {
						Task([]() { PollDialogue(false); });
					}
				}
			}).detach();
		});
	}

	void ResetClaims()
	{
		std::scoped_lock l(g_claimLock);
		g_claimedInConvo.clear();
		g_lastFiredKey = 0;
		g_openLastSpeaker = 0;
		g_openLastInfo = 0;
		g_dialogueOpen.store(false, std::memory_order_relaxed);
	}

	void Register()
	{
		static SpellCastSink        cast;
		static DeathSink            death;
		static SleepSink            sleep;
		static ContainerChangedSink container;
		static InputSink            input;
		static MenuOpenCloseSink    menu;

		if (auto* src = RE::ScriptEventSourceHolder::GetSingleton()) {
			src->AddEventSink<RE::TESSpellCastEvent>(&cast);
			src->AddEventSink<RE::TESDeathEvent>(&death);
			src->AddEventSink<RE::TESSleepStopEvent>(&sleep);
			src->AddEventSink<RE::TESContainerChangedEvent>(&container);
		}
		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(&menu);
		}
		if (auto* idm = RE::BSInputDeviceManager::GetSingleton()) {
			idm->AddEventSink<RE::InputEvent*>(&input);
		}
		StartDialoguePoller();
		logger::info("Event sinks registered, dialogue poller running");
	}
}
