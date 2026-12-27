#include "Divorce.h"
#include "Config.h"
#include "Forms.h"
#include "Native.h"
#include "Papyrus.h"
#include "Spouses.h"

namespace MM
{
	using namespace Util;

	namespace
	{
		constexpr float kCourierDelayDays = 1.0f;       // ~24 in-game hours after divorce
		constexpr float kMaramalGraceDays = 3.0f;       // 3 in-game days to pay Maramal
		constexpr std::int32_t kMinDebtGold = 100;      // floor if player had < 200 gold at divorce

		class PopupCallback : public RE::IMessageBoxCallback
		{
		public:
			explicit PopupCallback(std::function<void(std::uint8_t)> a_fn) : fn_(std::move(a_fn)) {}
			void Run(Message a_msg) override
			{
				const auto idx = static_cast<std::uint8_t>(a_msg);
				SKSE::GetTaskInterface()->AddTask([cb = fn_, idx]() {
					if (cb) cb(idx);
				});
			}

		private:
			std::function<void(std::uint8_t)> fn_;
		};

		bool ShowChoiceBox(const std::string& a_body, const std::vector<std::string>& a_buttons, std::function<void(std::uint8_t)> a_cb)
		{
			auto* factory = RE::MessageDataFactoryManager::GetSingleton();
			auto* uiStr = RE::InterfaceStrings::GetSingleton();
			auto* queue = RE::UIMessageQueue::GetSingleton();
			if (!factory || !uiStr || !queue) return false;
			auto* creator = factory->GetCreator<RE::MessageBoxData>(uiStr->messageBoxData);
			auto* data = creator ? creator->Create() : nullptr;
			if (!data) return false;
			data->bodyText = a_body;
			for (const auto& b : a_buttons) {
				data->buttonText.push_back(b.c_str());
			}
			data->callback = RE::make_smart<PopupCallback>(std::move(a_cb));
			queue->AddMessage(RE::MessageBoxMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kShow, data);
			return true;
		}

		RE::TESFaction* ResolveHoldCrimeFaction(RE::Actor* a_victim)
		{
			if (a_victim) {
				if (auto* cf = a_victim->GetCrimeFaction()) return cf;
				constexpr RE::FormID kHoldCrimes[] = {
					0x000267E3, 0x00028170, 0x00029DB0, 0x0002816D,
					0x0002816E, 0x0002816C, 0x0002816B, 0x000267EA, 0x0002816F
				};
				for (auto id : kHoldCrimes) {
					if (auto* f = RE::TESForm::LookupByID<RE::TESFaction>(id); f && FactionRank(a_victim, f) >= 0) {
						return f;
					}
				}
			}
			return Forms::Get().riftCrimeFaction;
		}
	}

	Divorce& Divorce::Get()
	{
		static Divorce d;
		return d;
	}

	void Divorce::SyncGlobal()
	{
		auto* g = Forms::Get().hasAnnulmentDebt;
		if (!g) return;
		const bool hasPayable = std::ranges::any_of(debts_, [](const DivorceDebt& d) {
			return d.state == DivorceDebt::State::kGracePeriod || d.state == DivorceDebt::State::kDefaulted;
		});
		g->value = hasPayable ? 1.0f : 0.0f;
	}

	void Divorce::OnGameLoaded()
	{
		std::scoped_lock l(lock_);
		popupOpen_ = false;
		for (auto id : blockedExSpouses_) {
			ApplyExSpouseLockout(id);
		}
		SyncGlobal();
	}

	void Divorce::OnDivorced(RE::Actor* a_actor, const std::string& a_name)
	{
		std::scoped_lock l(lock_);
		if (!Config().divorcePenalties || !a_actor) return;

		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !f.gold) return;

		const auto id = a_actor->GetFormID();
		const std::int32_t playerGold = ItemCount(player, f.gold);
		const std::int32_t halfGold = std::max<std::int32_t>(playerGold / 2, kMinDebtGold);
		const float now = GameDaysPassed();

		// Replace any existing debt for the same ex-spouse cleanly.
		std::erase_if(debts_, [id](const DivorceDebt& d) { return d.spouse == id; });

		DivorceDebt d;
		d.spouse = id;
		d.name = a_name;
		d.state = DivorceDebt::State::kPendingCourier;
		d.amount = halfGold;
		d.triggerDay = now + kCourierDelayDays;
		debts_.push_back(std::move(d));
		SyncGlobal();

		logger::info("Divorce penalty queued for {} [{:08X}]: {} gold (courier after day {:.2f})",
			a_name, id, halfGold, now + kCourierDelayDays);
		Notify(fmt::format("A marital annulment notice for {} ({} gold) will be delivered by courier.", a_name, halfGold));
	}

	void Divorce::OnCourierNoteReceived()
	{
		RE::FormID targetSpouse = 0;
		{
			std::scoped_lock l(lock_);
			for (const auto& d : debts_) {
				if (d.state == DivorceDebt::State::kCourierSent) {
					targetSpouse = d.spouse;
					break;
				}
			}
		}
		if (!targetSpouse) return;
		// Wait briefly so the courier's dialogue menu can close before showing the settlement popup.
		Later(700ms, [targetSpouse]() {
			Divorce::Get().ShowAnnulmentPopup(targetSpouse);
		});
	}

	void Divorce::ShowAnnulmentPopup(RE::FormID a_spouse)
	{
		std::scoped_lock l(lock_);
		if (popupOpen_) return;
		auto it = std::ranges::find_if(debts_, [a_spouse](const DivorceDebt& d) {
			return d.spouse == a_spouse && d.state == DivorceDebt::State::kCourierSent;
		});
		if (it == debts_.end()) return;

		if (PlayerBusy()) {
			Later(1000ms, [a_spouse]() { Divorce::Get().ShowAnnulmentPopup(a_spouse); });
			return;
		}

		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !f.gold) return;

		const std::int32_t playerGold = ItemCount(player, f.gold);
		const bool canPayNow = playerGold >= it->amount;

		const std::string body = fmt::format(
			"Notice of Marital Annulment\n\n"
			"On behalf of {}, the Temple of Mara claims half of your gold ({} gold) as marital settlement.\n\n"
			"Pay now to settle cleanly, ask Maramal for a 3-day grace period, or refuse (which will bar {} from remarriage or following and bring hired thugs).",
			it->name, it->amount, it->name);

		std::vector<std::string> buttons;
		if (canPayNow) {
			buttons.push_back(fmt::format("Pay Now ({} gold)", it->amount));
		}
		buttons.push_back(fmt::format("Pay Maramal within 3 days ({} gold)", it->amount));
		buttons.push_back("Refuse to Pay");

		popupOpen_ = true;
		if (!ShowChoiceBox(body, buttons, [a_spouse, canPayNow](std::uint8_t idx) {
				Divorce::Get().HandlePopupChoice(a_spouse, canPayNow, idx);
			})) {
			popupOpen_ = false;
			logger::warn("Could not open annulment message box; defaulting to 3-day Maramal grace period");
			it->state = DivorceDebt::State::kGracePeriod;
			it->deadlineDay = GameDaysPassed() + kMaramalGraceDays;
			SyncGlobal();
		}
	}

	void Divorce::HandlePopupChoice(RE::FormID a_spouse, bool a_hadEnoughGold, std::uint8_t a_choice)
	{
		std::scoped_lock l(lock_);
		popupOpen_ = false;
		auto it = std::ranges::find_if(debts_, [a_spouse](const DivorceDebt& d) {
			return d.spouse == a_spouse && d.state == DivorceDebt::State::kCourierSent;
		});
		if (it == debts_.end()) return;

		// Map button index: if canPayNow -> 0=PayNow, 1=Grace3Days, 2=Refuse; else -> 0=Grace3Days, 1=Refuse.
		const int action = a_hadEnoughGold ? static_cast<int>(a_choice) : static_cast<int>(a_choice) + 1;

		if (action == 0) {
			if (!PayDebt(a_spouse, false)) {
				// Gold changed between popup open and click: fall back to 3-day grace period.
				it->state = DivorceDebt::State::kGracePeriod;
				it->deadlineDay = GameDaysPassed() + kMaramalGraceDays;
				SyncGlobal();
				Notify(fmt::format("Not enough gold right now. You have 3 days to pay {} gold to Maramal (or via the F8 menu).", it->amount));
			}
			return;
		}
		if (action == 1) {
			it->state = DivorceDebt::State::kGracePeriod;
			it->deadlineDay = GameDaysPassed() + kMaramalGraceDays;
			SyncGlobal();
			logger::info("Annulment for {} deferred to Maramal (3 days, {} gold)", it->name, it->amount);
			Notify(fmt::format("You have 3 days to pay {} gold to Maramal (or via the F8 menu) to settle your annulment with {}.",
				it->amount, it->name));
			return;
		}

		// Refused
		DefaultDebt(*it);
	}

	bool Divorce::PayDebt(RE::FormID a_spouse, bool a_viaMaramal)
	{
		std::scoped_lock l(lock_);
		auto it = std::ranges::find_if(debts_, [a_spouse](const DivorceDebt& d) { return d.spouse == a_spouse; });
		if (it == debts_.end()) return false;

		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !f.gold) return false;

		const std::int32_t playerGold = ItemCount(player, f.gold);
		if (playerGold < it->amount) {
			Notify(fmt::format("You need {} gold to settle your annulment with {} (you have {}).",
				it->amount, it->name, playerGold));
			return false;
		}

		const std::string name = it->name;
		const std::int32_t amount = it->amount;
		const bool wasDefaulted = it->state == DivorceDebt::State::kDefaulted;

		player->RemoveItem(f.gold, amount, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
		Native::PlayFormSound(Native::kGoldDownSound);
		if (auto* ex = RE::TESForm::LookupByID<RE::Actor>(a_spouse); ex && !ex->IsDead()) {
			ex->AddObjectToContainer(f.gold, nullptr, amount, nullptr);
		}
		// Remove one annulment notice from player inventory if present.
		if (f.annulmentNote && ItemCount(player, f.annulmentNote) > 0) {
			player->RemoveItem(f.annulmentNote, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
		}

		debts_.erase(it);
		SyncGlobal();

		logger::info("Annulment debt for {} ({} gold) settled (viaMaramal={}, wasDefaulted={})", name, amount, a_viaMaramal, wasDefaulted);
		if (wasDefaulted) {
			Notify(fmt::format("Paid {} gold to settle your annulment with {}. No more hired thugs will be sent.", amount, name));
		} else if (a_viaMaramal) {
			Notify(fmt::format("Paid {} gold to Maramal to settle your annulment with {}.", amount, name));
		} else {
			Notify(fmt::format("Paid {} gold to settle your annulment with {}.", amount, name));
		}
		return true;
	}

	void Divorce::PayOldestViaMaramal()
	{
		RE::FormID target = 0;
		{
			std::scoped_lock l(lock_);
			for (const auto& d : debts_) {
				if (d.state == DivorceDebt::State::kGracePeriod || d.state == DivorceDebt::State::kDefaulted) {
					target = d.spouse;
					break;
				}
			}
		}
		if (target) PayDebt(target, true);
	}

	void Divorce::ApplyExSpouseLockout(RE::FormID a_ref)
	{
		auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_ref);
		if (!actor || actor->IsDead()) return;
		auto& f = Forms::Get();
		if (f.potentialMarriage) SetRank(actor, f.potentialMarriage, -1);
		if (f.potentialFollowerFaction) SetRank(actor, f.potentialFollowerFaction, -1);
		if (auto* cf = RE::TESForm::LookupByID<RE::TESFaction>(Forms::Vanilla::CurrentFollowerFaction)) {
			if (FactionRank(actor, cf) >= 0) {
				SetRank(actor, cf, -1);
				if (auto* avo = actor->AsActorValueOwner()) avo->SetActorValue(RE::ActorValue::kWaitingForPlayer, 0.0f);
			}
		}
		Native::EvaluateSoon(a_ref);
	}

	void Divorce::DefaultDebt(DivorceDebt& a_d)
	{
		a_d.state = DivorceDebt::State::kDefaulted;
		const float intervalDays = std::max(Config().divorceThugIntervalHours, 6.0f) / 24.0f;
		// First ambush arrives within min(interval, 12 hours) once outdoors in the wilderness.
		a_d.nextThugDay = GameDaysPassed() + std::min(intervalDays, 0.5f);
		blockedExSpouses_.insert(a_d.spouse);

		if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_d.spouse); actor && !actor->IsDead()) {
			SetRelationshipRank(actor, -2);
		}
		ApplyExSpouseLockout(a_d.spouse);
		SyncGlobal();

		logger::info("Annulment for {} [{:08X}] defaulted ({} gold): ex-spouse barred and thugs scheduled",
			a_d.name, a_d.spouse, a_d.amount);
		Notify(fmt::format("You defaulted on your annulment with {} ({} gold). Expect hired thugs in the wilderness—or pay Maramal to call them off.",
			a_d.name, a_d.amount));
	}

	bool Divorce::IsWildernessSafeForThugs(RE::PlayerCharacter* a_player) const
	{
		if (!a_player || PlayerBusy() || a_player->IsInCombat() || a_player->IsInMidair()) return false;
		auto* cell = a_player->GetParentCell();
		if (!cell || cell->IsInteriorCell() || !cell->IsAttached()) return false;
		if (auto* loc = a_player->GetCurrentLocation()) {
			if (loc->HasKeywordString("LocTypeCity") ||
			    loc->HasKeywordString("LocTypeTown") ||
			    loc->HasKeywordString("LocTypeHabitation") ||
			    loc->HasKeywordString("LocTypePlayerHouse")) {
				return false;
			}
		}
		return true;
	}

	void Divorce::SpawnWildernessThugs(const DivorceDebt& a_d)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* cell = player ? player->GetParentCell() : nullptr;
		if (!player || !cell) return;

		auto& f = Forms::Get();
		auto* thugBase = f.thugBase ? f.thugBase : f.thugFallback;
		if (!thugBase) {
			logger::warn("Cannot spawn divorce thugs: thug NPC base form not found");
			return;
		}

		const RE::NiPoint3 ppos = player->GetPosition();
		const float ang = player->GetAngleZ();
		// Spawn slightly behind/beside the player at ~950 units so they approach naturally.
		const RE::NiPoint3 back{ -std::sin(ang), -std::cos(ang), 0.0f };
		const RE::NiPoint3 right{ std::cos(ang), -std::sin(ang), 0.0f };
		constexpr float kOffsets[3] = { -120.0f, 0.0f, 120.0f };

		int spawned = 0;
		for (int i = 0; i < 3; ++i) {
			auto ref = player->PlaceObjectAtMe(thugBase, false);
			auto* thug = ref ? ref->As<RE::Actor>() : nullptr;
			if (!thug) continue;
			const RE::NiPoint3 desired = ppos + back * 950.0f + right * kOffsets[i];
			const RE::NiPoint3 pos = SnapToGround(cell, ppos, desired);
			thug->SetPosition(pos, true);
			if (i == 0 && f.thugContract) {
				thug->AddObjectToContainer(f.thugContract, nullptr, 1, nullptr);
			}
			Papyrus::CallMethod(thug, "Actor", "StartCombat", static_cast<RE::Actor*>(player));
			++spawned;
		}
		logger::info("Spawned {} hired thug(s) in the wilderness for defaulted annulment with {} ({} gold)",
			spawned, a_d.name, a_d.amount);
		if (spawned > 0) {
			Notify(fmt::format("Hired thugs sent by {} have caught up with you!", a_d.name));
		}
	}

	void Divorce::OnActorDeath(RE::Actor* a_victim, RE::Actor* a_killer)
	{
		if (!a_victim) return;
		const auto id = a_victim->GetFormID();

		std::scoped_lock l(lock_);
		auto it = std::ranges::find_if(debts_, [id](const DivorceDebt& d) { return d.spouse == id; });
		if (it == debts_.end()) return;

		const std::string name = it->name;
		const std::int32_t amount = it->amount;
		debts_.erase(it);
		SyncGlobal();

		if (a_killer && a_killer->IsPlayerRef()) {
			if (auto* cf = ResolveHoldCrimeFaction(a_victim)) {
				Papyrus::CallMethod(cf, "Faction", "ModCrimeGold", amount, false);
				logger::info("Player killed ex-spouse {} [{:08X}]: ended annulment debt and added {} bounty to {:08X}",
					name, id, amount, cf->GetFormID());
			}
			Notify(fmt::format("{} is dead. Your annulment debt is over, but a {} gold bounty has been added to the hold.", name, amount));
		} else {
			logger::info("Ex-spouse {} [{:08X}] died: ended annulment debt", name, id);
			Notify(fmt::format("{} has died. Your annulment debt has been cleared.", name));
		}
	}

	void Divorce::Update()
	{
		std::scoped_lock l(lock_);
		if (debts_.empty()) {
			SyncGlobal();
			return;
		}

		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		const float now = GameDaysPassed();

		// Clear debts whose ex-spouse died while unloaded / outside DeathSink.
		for (auto it = debts_.begin(); it != debts_.end();) {
			if (auto* ex = RE::TESForm::LookupByID<RE::Actor>(it->spouse); ex && ex->IsDead()) {
				logger::info("Ex-spouse {} [{:08X}] found dead during tick: clearing annulment debt", it->name, it->spouse);
				it = debts_.erase(it);
			} else {
				++it;
			}
		}

		for (auto& d : debts_) {
			switch (d.state) {
			case DivorceDebt::State::kPendingCourier:
				if (now >= d.triggerDay && !PlayerBusy()) {
					if (f.wiCourierQuest && f.annulmentNote) {
						Papyrus::CallMethod(f.wiCourierQuest, "WICourierScript", "AddItemToContainer",
							static_cast<RE::TESForm*>(f.annulmentNote));
						d.state = DivorceDebt::State::kCourierSent;
						logger::info("Dispatched WICourier with annulment notice for {} ({} gold)", d.name, d.amount);
					}
				}
				break;
			case DivorceDebt::State::kCourierSent:
				// If the player somehow already has the notice in inventory (e.g. saved mid-delivery), show popup.
				if (!popupOpen_ && player && f.annulmentNote && ItemCount(player, f.annulmentNote) > 0 && !PlayerBusy()) {
					ShowAnnulmentPopup(d.spouse);
				}
				break;
			case DivorceDebt::State::kGracePeriod:
				if (now >= d.deadlineDay) {
					DefaultDebt(d);
				}
				break;
			case DivorceDebt::State::kDefaulted:
				if (now >= d.nextThugDay && IsWildernessSafeForThugs(player)) {
					SpawnWildernessThugs(d);
					d.nextThugDay = now + std::max(Config().divorceThugIntervalHours, 6.0f) / 24.0f;
				}
				break;
			}
		}
		SyncGlobal();
	}

	bool Divorce::IsBlockedExSpouse(RE::FormID a_ref) const
	{
		std::scoped_lock l(lock_);
		return blockedExSpouses_.contains(a_ref);
	}

	bool Divorce::HasDebtFor(RE::FormID a_ref) const
	{
		std::scoped_lock l(lock_);
		return std::ranges::any_of(debts_, [a_ref](const DivorceDebt& d) { return d.spouse == a_ref; });
	}

	std::vector<DivorceDebt> Divorce::Snapshot() const
	{
		std::scoped_lock l(lock_);
		return debts_;
	}

	void Divorce::Save(SKSE::SerializationInterface* a_intfc) const
	{
		std::scoped_lock l(lock_);
		a_intfc->WriteRecordData(static_cast<std::uint32_t>(debts_.size()));
		for (const auto& d : debts_) {
			a_intfc->WriteRecordData(d.spouse);
			WriteString(a_intfc, d.name);
			a_intfc->WriteRecordData(static_cast<std::int32_t>(d.state));
			a_intfc->WriteRecordData(d.amount);
			a_intfc->WriteRecordData(d.triggerDay);
			a_intfc->WriteRecordData(d.deadlineDay);
			a_intfc->WriteRecordData(d.nextThugDay);
		}
		a_intfc->WriteRecordData(static_cast<std::uint32_t>(blockedExSpouses_.size()));
		for (auto id : blockedExSpouses_) {
			a_intfc->WriteRecordData(id);
		}
	}

	void Divorce::Load(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version)
	{
		std::scoped_lock l(lock_);
		Revert();
		if (a_version != 1) return;
		auto resolve = [&](RE::FormID a_old) -> RE::FormID {
			RE::FormID id = 0;
			return a_old && a_intfc->ResolveFormID(a_old, id) ? id : 0;
		};
		std::uint32_t n = 0;
		a_intfc->ReadRecordData(n);
		for (std::uint32_t i = 0; i < n && i < 256; ++i) {
			RE::FormID raw = 0;
			std::int32_t st = 0;
			DivorceDebt d;
			a_intfc->ReadRecordData(raw);
			d.name = ReadString(a_intfc);
			a_intfc->ReadRecordData(st);
			a_intfc->ReadRecordData(d.amount);
			a_intfc->ReadRecordData(d.triggerDay);
			a_intfc->ReadRecordData(d.deadlineDay);
			a_intfc->ReadRecordData(d.nextThugDay);
			if (const auto id = resolve(raw)) {
				d.spouse = id;
				d.state = static_cast<DivorceDebt::State>(std::clamp(st, 0, 3));
				debts_.push_back(std::move(d));
			}
		}
		a_intfc->ReadRecordData(n);
		for (std::uint32_t i = 0; i < n && i < 1024; ++i) {
			RE::FormID raw = 0;
			a_intfc->ReadRecordData(raw);
			if (const auto id = resolve(raw)) blockedExSpouses_.insert(id);
		}
	}

	void Divorce::Revert()
	{
		std::scoped_lock l(lock_);
		debts_.clear();
		blockedExSpouses_.clear();
		popupOpen_ = false;
	}
}
