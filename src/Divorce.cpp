#include "Divorce.h"
#include "Config.h"
#include "Courtship.h"
#include "Forms.h"
#include "Native.h"
#include "Papyrus.h"
#include "Spouses.h"

namespace MM
{
	using namespace Util;

	namespace
	{
		constexpr float kCourierDelayDays = 1.0f;            // ~24 in-game hours after divorce
		constexpr float kMessengerLoadGrace = 10.0f;         // seconds after spawning to allow 3D to load before treating as interrupted
		constexpr float kMessengerRetryCooldown = 60.0f;     // seconds before retrying messenger spawn after an interruption
		constexpr float kMessengerDeferCooldown = 5.0f;      // seconds before retrying spawn when no candidate spot is far enough
		constexpr float kMessengerMinSpawnDist = 500.0f;     // minimum horizontal distance from player after wall/ground snap
		constexpr int   kMessengerMaxAttempts = 3;           // failed messenger attempts before direct-delivery fallback
		constexpr float kMessengerApproachTimeout = 90.0f;   // seconds before direct-delivery fallback if messenger cannot reach player
		constexpr float kMessengerLeaveTimeout = 75.0f;      // hard safety-net timeout (seconds) before despawning leaving messenger
		constexpr float kMaramalGraceDays = 3.0f;            // 3 in-game days to pay Maramal
		constexpr std::int32_t kMinDebtGold = 100;           // floor if player had < 200 gold at divorce

		bool IsDirectDeliverySafe(RE::PlayerCharacter* a_player)
		{
			return a_player && !PlayerBusy() && !a_player->IsInCombat() && !Courtship::Get().IsWeddingActive();
		}

		bool GetCameraView(const RE::PlayerCharacter* a_player, RE::NiPoint3& a_camPos, RE::NiPoint3& a_camFwd, float& a_halfFovRad)
		{
			float fovDeg = 80.0f;
			if (auto* cam = RE::PlayerCamera::GetSingleton()) {
				if (cam->worldFOV > 20.0f && cam->worldFOV < 160.0f) {
					fovDeg = cam->worldFOV;
				}
				if (cam->cameraRoot) {
					a_camPos = cam->cameraRoot->world.translate;
					const auto& r = cam->cameraRoot->world.rotate;
					a_camFwd = RE::NiPoint3{ r.entry[0][1], r.entry[1][1], r.entry[2][1] };
					const float len = a_camFwd.Length();
					if (len > 1e-4f) {
						a_camFwd /= len;
						a_halfFovRad = (fovDeg * 0.5f) * (3.14159265f / 180.0f);
						return true;
					}
				}
			}
			if (!a_player) return false;
			a_camPos = a_player->GetPosition();
			const float ang = a_player->GetAngleZ();
			a_camFwd = RE::NiPoint3{ std::sin(ang), std::cos(ang), 0.0f };
			a_halfFovRad = (fovDeg * 0.5f) * (3.14159265f / 180.0f);
			return true;
		}

		bool IsInCameraView(const RE::NiPoint3& a_point, const RE::PlayerCharacter* a_player, float a_extraMarginDeg = 12.0f)
		{
			RE::NiPoint3 camPos, camFwd;
			float halfFovRad = 0.7f;
			if (!GetCameraView(a_player, camPos, camFwd, halfFovRad)) return false;

			const float cosThresh = std::cos(std::min(halfFovRad + a_extraMarginDeg * (3.14159265f / 180.0f), 1.48f));
			const RE::NiPoint3 samples[2] = {
				a_point,
				RE::NiPoint3{ a_point.x, a_point.y, a_point.z + 120.0f }
			};
			for (const auto& pt : samples) {
				RE::NiPoint3 toPt = pt - camPos;
				const float len = toPt.Length();
				if (len < 1e-3f) return true;
				toPt /= len;
				if (camFwd.Dot(toPt) >= cosThresh) {
					return true;
				}
			}
			return false;
		}

		std::int32_t RefusalAmount(std::int32_t a_amount)
		{
			return (a_amount * 3 + 1) / 2;  // +50%, rounded up
		}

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

		bool ShowChoiceBox(const std::string& a_body, const std::vector<std::string>& a_buttons,
			std::function<void(std::uint8_t)> a_cb, std::int32_t a_cancelOption = -1)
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
			data->unk3C = a_cancelOption;  // cancelOptionIndex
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

		RE::BGSRefAlias* MessengerAliasByID(RE::TESQuest* a_q, std::uint32_t a_id)
		{
			if (!a_q) return nullptr;
			for (auto* base : a_q->aliases) {
				if (base && base->aliasID == a_id && base->GetVMTypeID() == RE::BGSRefAlias::VMTYPEID) {
					return static_cast<RE::BGSRefAlias*>(base);
				}
			}
			return nullptr;
		}

		bool RemoveNoticeFromCourierChest()
		{
			auto& f = Forms::Get();
			if (!f.wiCourierContainer || !f.annulmentNote) return false;
			if (ItemCount(f.wiCourierContainer, f.annulmentNote) <= 0) return false;
			f.wiCourierContainer->RemoveItem(f.annulmentNote, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
			if (f.wiCourierItemCount) {
				std::int32_t remaining = 0;
				for (const auto& [obj, entry] : f.wiCourierContainer->GetInventory()) {
					if (obj && entry.first > 0) remaining += entry.first;
				}
				f.wiCourierItemCount->value = static_cast<float>(remaining);
			}
			return true;
		}
	}

	void Divorce::DeliverNoticeDirect(RE::PlayerCharacter* a_player, DivorceDebt& a_d, const char* a_reason)
	{
		if (!a_player) return;
		auto& f = Forms::Get();
		const char* cellName = (a_player->GetParentCell() && a_player->GetParentCell()->GetFormEditorID())
			? a_player->GetParentCell()->GetFormEditorID() : "?";
		const char* locName = (a_player->GetCurrentLocation() && a_player->GetCurrentLocation()->GetName())
			? a_player->GetCurrentLocation()->GetName() : "none";
		a_d.state = DivorceDebt::State::kCourierSent;
		a_d.deadlineDay = 0.0f;

		bool deliveredItem = false;
		if (f.annulmentNote) {
			const auto before = ItemCount(a_player, f.annulmentNote);
			a_player->AddObjectToContainer(f.annulmentNote, nullptr, 1, nullptr);
			if (ItemCount(a_player, f.annulmentNote) > before) {
				Native::PlayPickupSound(f.annulmentNote);
				deliveredItem = true;
			} else {
				logger::error("Messenger direct-delivery fallback ({}): failed to add annulment notice to player inventory for {} ({} gold); opening debt popup directly",
					a_reason, a_d.name, a_d.amount);
			}
		} else {
			logger::error("Messenger direct-delivery fallback ({}): annulment notice form (0x832) is null for {} ({} gold); opening debt popup directly",
				a_reason, a_d.name, a_d.amount);
		}

		logger::info("Messenger direct-delivery fallback ({}) for {} ({} gold): cell={} loc={} itemDelivered={}",
			a_reason, a_d.name, a_d.amount, cellName, locName, deliveredItem);
		Notify(fmt::format("A Temple of Mara annulment notice for {} ({} gold) has reached you.", a_d.name, a_d.amount));

		if (!deliveredItem) {
			pendingPopupSpouse_ = a_d.spouse;
			const RE::FormID sp = a_d.spouse;
			Later(700ms, [sp]() {
				Divorce::Get().ShowAnnulmentPopup(sp);
			});
		}
	}

	Divorce& Divorce::Get()
	{
		static Divorce d;
		return d;
	}

	void Divorce::SyncGlobal()
	{
		std::scoped_lock l(lock_);
		auto* g = Forms::Get().hasAnnulmentDebt;
		if (!g) return;
		if (!Config().divorcePenalties) {
			g->value = 0.0f;
			return;
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* gold = Forms::Get().gold;
		const std::int32_t playerGold = (player && gold) ? ItemCount(player, gold) : 0;
		const bool hasAffordable = std::ranges::any_of(debts_, [playerGold](const DivorceDebt& d) {
			return playerGold >= d.amount;
		});
		g->value = hasAffordable ? 1.0f : 0.0f;
	}

	void Divorce::RefreshEstimatedPenalty()
	{
		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !f.gold) return;
		const std::int32_t halfGold = std::max<std::int32_t>(ItemCount(player, f.gold) / 2, kMinDebtGold);
		estimatedPenalty_.store(halfGold, std::memory_order_relaxed);
	}

	void Divorce::ConsumeOneNotice(RE::PlayerCharacter* a_player)
	{
		auto& f = Forms::Get();
		if (a_player && f.annulmentNote && ItemCount(a_player, f.annulmentNote) > 0) {
			a_player->RemoveItem(f.annulmentNote, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
		}
	}

	void Divorce::MigrateLegacyCourierChest()
	{
		auto& f = Forms::Get();
		if (!f.wiCourierContainer || !f.annulmentNote) return;
		const std::int32_t count = ItemCount(f.wiCourierContainer, f.annulmentNote);
		if (count <= 0) return;
		f.wiCourierContainer->RemoveItem(f.annulmentNote, count, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
		if (f.wiCourierItemCount) {
			std::int32_t remaining = 0;
			for (const auto& [obj, entry] : f.wiCourierContainer->GetInventory()) {
				if (obj && entry.first > 0) remaining += entry.first;
			}
			f.wiCourierItemCount->value = static_cast<float>(remaining);
		}
		logger::info("Migrated {} legacy annulment notice(s) out of WICourierContainer to Temple of Mara messenger", count);
	}

	void Divorce::CleanupMessenger()
	{
		auto& f = Forms::Get();
		if (f.messengerQuest) {
			if (auto* al = MessengerAliasByID(f.messengerQuest, 0)) Papyrus::CallAliasMethod(al, "ReferenceAlias", "Clear");
			if (auto* al = MessengerAliasByID(f.messengerQuest, 1)) Papyrus::CallAliasMethod(al, "ReferenceAlias", "Clear");
			if (Running(f.messengerQuest)) {
				Papyrus::CallMethod(f.messengerQuest, "Quest", "SetStage", 20);
				Papyrus::CallMethod(f.messengerQuest, "Quest", "Stop");
			}
		}
		if (messengerRef_) {
			if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(messengerRef_)) {
				r->Disable();
				r->SetDelete(true);
			}
			messengerRef_ = 0;
		}
		if (leaveMarkerRef_) {
			if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(leaveMarkerRef_)) {
				r->Disable();
				r->SetDelete(true);
			}
			leaveMarkerRef_ = 0;
		}
		messengerPhase_ = MessengerPhase::kIdle;
		messengerSpouse_ = 0;
		messengerElapsed_ = 0.0f;
		messengerReevalAccum_ = 0.0f;
		messengerLeaveApplied_ = false;
		messengerLeaveRetryAccum_ = 0.0f;
		messengerLeaveLastPos_ = {};
		messengerLeaveHasPos_ = false;
	}

	bool Divorce::IsSettlementOutdoorsSafe(RE::PlayerCharacter* a_player) const
	{
		if (!a_player || PlayerBusy() || a_player->IsInCombat() || a_player->IsInMidair() || a_player->IsOnMount()) return false;
		if (Courtship::Get().IsWeddingActive()) return false;
		if (auto* cm = RE::ControlMap::GetSingleton(); cm && !cm->IsMovementControlsEnabled()) return false;
		auto* cell = a_player->GetParentCell();
		if (!cell || cell->IsInteriorCell() || !cell->IsAttached()) return false;
		auto* loc = a_player->GetCurrentLocation();
		if (!loc) return false;
		return loc->HasKeywordString("LocTypeCity") ||
		       loc->HasKeywordString("LocTypeTown") ||
		       loc->HasKeywordString("LocTypeHabitation");
	}

	Divorce::SpawnResult Divorce::SpawnMessenger(DivorceDebt& a_d)
	{
		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* cell = player ? player->GetParentCell() : nullptr;
		auto* xmarker = RE::TESForm::LookupByID<RE::TESBoundObject>(Forms::Vanilla::XMarkerHeading);
		if (!player || !cell || !f.messengerNPC || !f.messengerQuest || !xmarker) {
			logger::warn("Cannot spawn Temple of Mara messenger: missing forms");
			return SpawnResult::kFailed;
		}

		const RE::NiPoint3 ppos = player->GetPosition();
		RE::NiPoint3 camPos, camFwd;
		float halfFovRad = 0.7f;
		GetCameraView(player, camPos, camFwd, halfFovRad);
		RE::NiPoint3 fwd2D{ camFwd.x, camFwd.y, 0.0f };
		if (const float fwdLen = fwd2D.Length(); fwdLen > 1e-4f) {
			fwd2D /= fwdLen;
		} else {
			const float ang = player->GetAngleZ();
			fwd2D = RE::NiPoint3{ std::sin(ang), std::cos(ang), 0.0f };
		}
		const RE::NiPoint3 back{ -fwd2D.x, -fwd2D.y, 0.0f };
		const RE::NiPoint3 right{ fwd2D.y, -fwd2D.x, 0.0f };

		// Prefer a ground-valid spawn spot outside the active camera view, at least kMessengerMinSpawnDist away.
		const RE::NiPoint3 candidates[] = {
			ppos + back * 1100.0f,
			ppos + back * 950.0f + right * 450.0f,
			ppos + back * 950.0f - right * 450.0f,
			ppos + back * 750.0f,
			ppos + right * 900.0f,
			ppos - right * 900.0f,
		};
		RE::NiPoint3 spawnPos{};
		bool foundOutOfView = false;
		bool foundGround = false;
		RE::NiPoint3 groundFallback{};
		bool foundFarOutOfView = false;
		RE::NiPoint3 outOfViewFallback{};
		bool foundAnyFar = false;
		RE::NiPoint3 anyFarFallback{};
		for (const auto& c : candidates) {
			const auto snapped = SnapToGround(cell, ppos, c);
			const float dist2D = std::hypot(snapped.x - ppos.x, snapped.y - ppos.y);
			if (dist2D < kMessengerMinSpawnDist) {
				continue;
			}
			const bool goodHeight = std::abs(snapped.z - ppos.z) <= 250.0f;
			const bool outOfView = !IsInCameraView(snapped, player);
			if (goodHeight && outOfView) {
				spawnPos = snapped;
				foundOutOfView = true;
				break;
			}
			if (goodHeight && !foundGround) {
				groundFallback = snapped;
				foundGround = true;
			}
			if (outOfView && !foundFarOutOfView) {
				outOfViewFallback = snapped;
				foundFarOutOfView = true;
			}
			if (!foundAnyFar) {
				anyFarFallback = snapped;
				foundAnyFar = true;
			}
		}
		if (!foundOutOfView) {
			if (foundGround) {
				spawnPos = groundFallback;
			} else if (foundFarOutOfView) {
				spawnPos = outOfViewFallback;
			} else if (foundAnyFar) {
				spawnPos = anyFarFallback;
			} else {
				logger::info("Deferring Temple of Mara messenger spawn for {}: no candidate spot >= {:.0f} units away; retrying in {:.0f}s",
					a_d.name, kMessengerMinSpawnDist, kMessengerDeferCooldown);
				return SpawnResult::kDeferred;
			}
		}

		auto markerPtr = player->PlaceObjectAtMe(xmarker, false);
		if (!markerPtr) return SpawnResult::kFailed;
		markerPtr->SetPosition(spawnPos);

		auto msgPtr = markerPtr->PlaceObjectAtMe(f.messengerNPC, false);
		auto* msgActor = msgPtr ? msgPtr->As<RE::Actor>() : nullptr;
		if (!msgActor) {
			markerPtr->Disable();
			markerPtr->SetDelete(true);
			return SpawnResult::kFailed;
		}
		msgActor->SetPosition(spawnPos, true);

		messengerRef_ = msgActor->GetFormID();
		leaveMarkerRef_ = markerPtr->GetFormID();
		messengerSpouse_ = a_d.spouse;
		messengerPhase_ = MessengerPhase::kApproaching;
		messengerElapsed_ = 0.0f;
		messengerReevalAccum_ = 0.0f;
		messengerLeaveApplied_ = false;
		messengerLeaveRetryAccum_ = 0.0f;
		messengerLeaveLastPos_ = {};
		messengerLeaveHasPos_ = false;
		a_d.state = DivorceDebt::State::kCourierSent;
		a_d.deadlineDay = 0.0f;

		if (Running(f.messengerQuest)) {
			Papyrus::CallMethod(f.messengerQuest, "Quest", "Stop");
		}
		f.messengerQuest->Reset();
		Papyrus::CallMethod(f.messengerQuest, "Quest", "Start");

		const RE::FormID msgID = messengerRef_;
		const RE::FormID mkID = leaveMarkerRef_;
		Later(300ms, [msgID, mkID]() {
			auto& f2 = Forms::Get();
			if (!f2.messengerQuest) return;
			auto* m = RE::TESForm::LookupByID<RE::Actor>(msgID);
			auto* mk = RE::TESForm::LookupByID<RE::TESObjectREFR>(mkID);
			if (!m || !mk) return;
			if (auto* al0 = MessengerAliasByID(f2.messengerQuest, 0)) Papyrus::CallAliasMethod(al0, "ReferenceAlias", "ForceRefTo", m);
			if (auto* al1 = MessengerAliasByID(f2.messengerQuest, 1)) Papyrus::CallAliasMethod(al1, "ReferenceAlias", "ForceRefTo", mk);
			Papyrus::CallMethod(f2.messengerQuest, "Quest", "SetStage", 0);
			m->EvaluatePackage(true, false);
			Native::EvaluateSoon(msgID);
		});

		logger::info("Spawned Temple of Mara messenger [{:08X}] for {} ({} gold) at dist={:.0f}",
			messengerRef_, a_d.name, a_d.amount, spawnPos.GetDistance(ppos));
		return SpawnResult::kSpawned;
	}

	void Divorce::OnMessengerGreeted(RE::Actor* a_speaker)
	{
		std::scoped_lock l(lock_);
		if (messengerPhase_ != MessengerPhase::kApproaching) return;
		if (!a_speaker || a_speaker->GetFormID() != messengerRef_) return;

		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (f.messengerQuest) {
			Papyrus::CallMethod(f.messengerQuest, "Quest", "SetStage", 10);
		}
		messengerPhase_ = MessengerPhase::kLeaving;
		messengerElapsed_ = 0.0f;
		messengerReevalAccum_ = 0.0f;
		messengerLeaveApplied_ = false;
		messengerLeaveRetryAccum_ = 0.0f;
		messengerLeaveLastPos_ = {};
		messengerLeaveHasPos_ = false;
		messengerFailCount_.erase(messengerSpouse_);

		auto it = std::ranges::find_if(debts_, [sp = messengerSpouse_](const DivorceDebt& d) {
			return d.spouse == sp && d.state == DivorceDebt::State::kCourierSent;
		});
		if (it != debts_.end() && player) {
			bool deliveredItem = false;
			if (f.annulmentNote) {
				const auto before = ItemCount(player, f.annulmentNote);
				player->AddObjectToContainer(f.annulmentNote, nullptr, 1, nullptr);
				if (ItemCount(player, f.annulmentNote) > before) {
					Native::PlayPickupSound(f.annulmentNote);
					logger::info("Temple of Mara messenger delivered annulment notice for {} ({} gold)", it->name, it->amount);
					deliveredItem = true;
				} else {
					logger::error("Temple of Mara messenger failed to add annulment notice to player inventory for {} ({} gold); opening debt popup directly",
						it->name, it->amount);
				}
			} else {
				logger::error("Temple of Mara messenger: annulment notice form (0x832) is null for {} ({} gold); opening debt popup directly",
					it->name, it->amount);
			}
			if (!deliveredItem) {
				pendingPopupSpouse_ = it->spouse;
				const RE::FormID sp = it->spouse;
				Later(700ms, [sp]() {
					Divorce::Get().ShowAnnulmentPopup(sp);
				});
			}
		}
	}

	void Divorce::TickMessenger(RE::PlayerCharacter* a_player, float a_dt)
	{
		if (messengerPhase_ == MessengerPhase::kIdle) return;

		auto* msg = messengerRef_ ? RE::TESForm::LookupByID<RE::Actor>(messengerRef_) : nullptr;
		auto* pCell = a_player ? a_player->GetParentCell() : nullptr;
		const bool playerIndoors = !pCell || pCell->IsInteriorCell();
		const float dist = (msg && a_player && msg->GetParentCell() && !playerIndoors &&
			msg->GetWorldspace() == a_player->GetWorldspace())
			? msg->GetPosition().GetDistance(a_player->GetPosition())
			: 1e9f;

		const bool loaded = msg && msg->Is3DLoaded();
		const bool inView = loaded && !playerIndoors && IsInCameraView(msg->GetPosition(), a_player);

		if (messengerPhase_ == MessengerPhase::kLeaving) {
			if (!msg || !loaded || playerIndoors) {
				logger::info("Despawning departing Temple of Mara messenger (dist={:.0f}, elapsed={:.0f}s, inView={})",
					dist, messengerElapsed_, inView);
				CleanupMessenger();
				return;
			}

			auto* ui = RE::UI::GetSingleton();
			if (!ui || !ui->GameIsPaused()) {
				messengerElapsed_ += a_dt;
			}

			const bool dialogueMenuOpen = ui && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
			bool inDialogueWithMsg = false;
			if (dialogueMenuOpen) {
				if (auto* mtm = RE::MenuTopicManager::GetSingleton()) {
					if (auto sp = mtm->speaker.get(); sp && sp->GetFormID() == messengerRef_) {
						inDialogueWithMsg = true;
					}
				}
			}

			if (dialogueMenuOpen || inDialogueWithMsg) {
				if (messengerElapsed_ >= kMessengerLeaveTimeout) {
					logger::info("Despawning departing Temple of Mara messenger (dist={:.0f}, elapsed={:.0f}s, inView={}, dialogueOpen=true)",
						dist, messengerElapsed_, inView);
					CleanupMessenger();
				}
				return;
			}

			if (!msg->IsDead()) {
				if (!messengerLeaveApplied_) {
					messengerLeaveApplied_ = true;
					messengerLeaveRetryAccum_ = 0.0f;
					messengerLeaveLastPos_ = msg->GetPosition();
					messengerLeaveHasPos_ = true;
					if (auto* q = Forms::Get().messengerQuest; q && q->GetCurrentStageID() < 10) {
						Papyrus::CallMethod(q, "Quest", "SetStage", 10);
					}
					msg->EvaluatePackage(true, false);
					Native::EvaluateSoon(messengerRef_);
					logger::info("Dialogue closed; applying leave package to Temple of Mara messenger [{:08X}] (dist={:.0f})",
						messengerRef_, dist);
				} else {
					messengerLeaveRetryAccum_ += a_dt;
					if (messengerLeaveRetryAccum_ >= 3.0f) {
						messengerLeaveRetryAccum_ = 0.0f;
						const auto curPos = msg->GetPosition();
						const float moved = messengerLeaveHasPos_ ? curPos.GetDistance(messengerLeaveLastPos_) : 0.0f;
						messengerLeaveLastPos_ = curPos;
						messengerLeaveHasPos_ = true;
						auto* leaveMk = leaveMarkerRef_ ? RE::TESForm::LookupByID<RE::TESObjectREFR>(leaveMarkerRef_) : nullptr;
						const bool atLeaveMarker = leaveMk && curPos.GetDistance(leaveMk->GetPosition()) < 150.0f;
						const bool onLeavePkg = msg->GetCurrentPackage() == Forms::Get().messengerLeavePkg;
						if (!atLeaveMarker && (!onLeavePkg || moved < 25.0f)) {
							if (auto* q = Forms::Get().messengerQuest; q && q->GetCurrentStageID() < 10) {
								Papyrus::CallMethod(q, "Quest", "SetStage", 10);
							}
							msg->EvaluatePackage(true, false);
							logger::info("Retrying leave package for Temple of Mara messenger [{:08X}] (moved={:.0f}, dist={:.0f}, onLeavePkg={})",
								messengerRef_, moved, dist, onLeavePkg);
						}
					}
				}
			}

			const bool outOfSightDone = !inView && (dist > 1100.0f || messengerElapsed_ >= 35.0f);
			if (outOfSightDone || messengerElapsed_ >= kMessengerLeaveTimeout) {
				logger::info("Despawning departing Temple of Mara messenger (dist={:.0f}, elapsed={:.0f}s, inView={})",
					dist, messengerElapsed_, inView);
				CleanupMessenger();
			}
			return;
		}

		// kApproaching
		messengerElapsed_ += a_dt;
		auto it = std::ranges::find_if(debts_, [sp = messengerSpouse_](const DivorceDebt& d) { return d.spouse == sp; });
		if (it == debts_.end() || !Config().divorcePenalties) {
			// Debt was paid/cleared early or penalties turned off while approaching.
			if (!msg || !loaded || playerIndoors || (!inView && dist > 1100.0f)) {
				CleanupMessenger();
			} else {
				if (auto* q = Forms::Get().messengerQuest) Papyrus::CallMethod(q, "Quest", "SetStage", 10);
				messengerPhase_ = MessengerPhase::kLeaving;
				messengerElapsed_ = 0.0f;
				messengerLeaveApplied_ = false;
				messengerLeaveRetryAccum_ = 0.0f;
				messengerLeaveHasPos_ = false;
				msg->EvaluatePackage(true, false);
			}
			return;
		}

		const bool loadTimedOut = !msg || (!loaded && messengerElapsed_ >= kMessengerLoadGrace);
		if (loadTimedOut || (msg && msg->IsDead()) || playerIndoors || dist > 3500.0f) {
			// Player left the area or messenger failed to load/was interrupted before greeting.
			const RE::FormID sp = messengerSpouse_;
			const int fails = ++messengerFailCount_[sp];
			if (fails >= kMessengerMaxAttempts) {
				if (!popupOpen_ && IsDirectDeliverySafe(a_player)) {
					logger::info("Temple of Mara messenger interrupted {}/{} times (loaded={}, indoors={}, dist={:.0f}); using direct delivery fallback",
						fails, kMessengerMaxAttempts, loaded, playerIndoors, dist);
					messengerFailCount_.erase(sp);
					CleanupMessenger();
					DeliverNoticeDirect(a_player, *it, "messenger exceeded retry cap");
				} else {
					if (it->state == DivorceDebt::State::kCourierSent) {
						it->state = DivorceDebt::State::kPendingCourier;
					}
					logger::info("Temple of Mara messenger interrupted {}/{} times (loaded={}, indoors={}, dist={:.0f}); holding direct delivery until player is out of combat, dialogue, and weddings",
						fails, kMessengerMaxAttempts, loaded, playerIndoors, dist);
					CleanupMessenger();
				}
				return;
			}
			messengerCooldown_ = kMessengerRetryCooldown;
			if (it->state == DivorceDebt::State::kCourierSent) {
				it->state = DivorceDebt::State::kPendingCourier;
			}
			logger::info("Temple of Mara messenger interrupted before greeting ({}/{}, loaded={}, indoors={}, dist={:.0f}); cooling down {:.0f}s",
				fails, kMessengerMaxAttempts, loaded, playerIndoors, dist, kMessengerRetryCooldown);
			CleanupMessenger();
			return;
		}

		messengerReevalAccum_ += a_dt;
		if (loaded && messengerReevalAccum_ >= 15.0f) {
			messengerReevalAccum_ = 0.0f;
			msg->EvaluatePackage(true, false);
		}

		if (messengerElapsed_ >= kMessengerApproachTimeout && !popupOpen_ && IsDirectDeliverySafe(a_player)) {
			logger::info("Temple of Mara messenger could not reach player after {:.0f}s (dist={:.0f}); using direct delivery fallback",
				messengerElapsed_, dist);
			messengerFailCount_.erase(messengerSpouse_);
			CleanupMessenger();
			DeliverNoticeDirect(a_player, *it, "messenger could not reach player");
		}
	}

	void Divorce::OnGameLoaded()
	{
		std::scoped_lock l(lock_);
		popupOpen_ = false;
		pendingPopupSpouse_ = 0;
		sffBlockedPrev_.clear();
		sffRemindTicks_ = 0;
		messengerCooldown_ = 0.0f;
		messengerFailCount_.clear();
		CleanupMessenger();
		MigrateLegacyCourierChest();
		const float now = GameDaysPassed();
		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		const bool playerHasNote = player && f.annulmentNote && ItemCount(player, f.annulmentNote) > 0;
		for (auto& d : debts_) {
			if (d.state == DivorceDebt::State::kCourierSent && !playerHasNote) {
				// Hand over any in-flight vanilla courier notice (or interrupted messenger) to the Temple of Mara messenger.
				d.state = DivorceDebt::State::kPendingCourier;
				d.triggerDay = std::min(d.triggerDay, now);
				d.deadlineDay = 0.0f;
			}
		}
		if (Config().divorcePenalties) {
			pausedAtDay_ = -1.0f;
			for (auto id : blockedExSpouses_) {
				if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id); a && !a->IsDead() && f.sffManaged && FactionRank(a, f.sffManaged) >= 0) {
					sffBlockedPrev_.insert(id);
				}
				ApplyExSpouseLockout(id, false);
			}
		} else {
			pausedAtDay_ = debts_.empty() ? -1.0f : now;
		}
		RefreshEstimatedPenalty();
		SyncGlobal();
	}

	void Divorce::OnDivorced(RE::Actor* a_actor, const std::string& a_name)
	{
		bool created = false;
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
			created = true;

			logger::info("Divorce penalty queued for {} [{:08X}]: {} gold (messenger after day {:.2f})",
				a_name, id, halfGold, now + kCourierDelayDays);
			Notify(fmt::format("A Temple of Mara messenger will deliver an annulment notice for {} ({} gold).", a_name, halfGold));
		}
		if (created) Courtship::Get().RefreshGlobals();
	}

	void Divorce::OnRemarried(RE::FormID a_ref)
	{
		if (!a_ref) return;
		bool changed = false;
		{
			std::scoped_lock l(lock_);
			auto& f = Forms::Get();
			bool restoreFollower = false;
			bool wasCourierSent = false;
			for (const auto& d : debts_) {
				if (d.spouse == a_ref) {
					if (d.hadFollowerFaction) restoreFollower = true;
					if (d.state == DivorceDebt::State::kCourierSent) wasCourierSent = true;
				}
			}
			const auto erasedDebt = std::erase_if(debts_, [a_ref](const DivorceDebt& d) { return d.spouse == a_ref; });
			const auto erasedBlock = blockedExSpouses_.erase(a_ref);
			sffBlockedPrev_.erase(a_ref);
			messengerFailCount_.erase(a_ref);
			if (wasCourierSent) RemoveNoticeFromCourierChest();
			if (restoreFollower && f.potentialFollowerFaction) {
				if (auto* ex = RE::TESForm::LookupByID<RE::Actor>(a_ref); ex && !ex->IsDead()) {
					SetRank(ex, f.potentialFollowerFaction, 0);
					Native::EvaluateSoon(a_ref);
				}
			}
			if (erasedDebt > 0 || erasedBlock > 0) {
				logger::info("Cleared annulment state for remarried spouse [{:08X}] (debt={}, block={}, restoredFollower={})",
					a_ref, erasedDebt, erasedBlock, restoreFollower);
				SyncGlobal();
				changed = erasedDebt > 0;
			}
		}
		if (changed) Courtship::Get().RefreshGlobals();
	}

	void Divorce::ClearAll()
	{
		{
			std::scoped_lock l(lock_);
			auto& f = Forms::Get();
			for (const auto& d : debts_) {
				if (d.state == DivorceDebt::State::kCourierSent) RemoveNoticeFromCourierChest();
				if (blockedExSpouses_.contains(d.spouse)) {
					if (auto* ex = RE::TESForm::LookupByID<RE::Actor>(d.spouse); ex && !ex->IsDead()) {
						if (d.hadMarriageFaction && f.potentialMarriage) SetRank(ex, f.potentialMarriage, 0);
						if (d.hadFollowerFaction && f.potentialFollowerFaction) SetRank(ex, f.potentialFollowerFaction, 0);
						Native::EvaluateSoon(d.spouse);
					}
				}
			}
			debts_.clear();
			blockedExSpouses_.clear();
			sffBlockedPrev_.clear();
			messengerFailCount_.clear();
			messengerCooldown_ = 0.0f;
			pausedAtDay_ = -1.0f;
			sffRemindTicks_ = 0;
			popupOpen_ = false;
			pendingPopupSpouse_ = 0;
			SyncGlobal();
			logger::info("Cleared all divorce annulment debts and ex-spouse blocks");
		}
		Courtship::Get().RefreshGlobals();
	}

	void Divorce::OnCourierNoteReceived()
	{
		RE::FormID targetSpouse = 0;
		bool hasOpenPayableDebt = false;
		{
			std::scoped_lock l(lock_);
			for (const auto& d : debts_) {
				if (d.state == DivorceDebt::State::kCourierSent) {
					targetSpouse = d.spouse;
					break;
				}
				if (d.state == DivorceDebt::State::kGracePeriod ||
				    d.state == DivorceDebt::State::kDefaulted ||
				    d.state == DivorceDebt::State::kRefused) {
					hasOpenPayableDebt = true;
				}
			}
		}
		if (!targetSpouse) {
			// Leftover notice delivered after the debt was already paid or fell back to Maramal.
			ConsumeOneNotice(RE::PlayerCharacter::GetSingleton());
			if (hasOpenPayableDebt) {
				Notify("The annulment notice arrived late - you can settle your open annulment with Maramal or in the F8 menu.");
			} else {
				Notify("The annulment notice is outdated and was discarded.");
			}
			return;
		}
		if (!Config().divorcePenalties) return;
		// Wait briefly so the courier's dialogue menu can close before showing the settlement popup.
		Later(700ms, [targetSpouse]() {
			Divorce::Get().ShowAnnulmentPopup(targetSpouse);
		});
	}

	void Divorce::ShowAnnulmentPopup(RE::FormID a_spouse)
	{
		std::scoped_lock l(lock_);
		if (popupOpen_ || !Config().divorcePenalties) {
			if (pendingPopupSpouse_ == a_spouse) pendingPopupSpouse_ = 0;
			return;
		}
		auto it = std::ranges::find_if(debts_, [a_spouse](const DivorceDebt& d) {
			return d.spouse == a_spouse && d.state == DivorceDebt::State::kCourierSent;
		});
		if (it == debts_.end()) {
			if (pendingPopupSpouse_ == a_spouse) pendingPopupSpouse_ = 0;
			return;
		}

		if (PlayerBusy()) {
			pendingPopupSpouse_ = a_spouse;
			Later(1000ms, [a_spouse]() { Divorce::Get().ShowAnnulmentPopup(a_spouse); });
			return;
		}
		if (pendingPopupSpouse_ == a_spouse) pendingPopupSpouse_ = 0;

		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !f.gold) return;

		const std::int32_t playerGold = ItemCount(player, f.gold);
		const bool canPayNow = playerGold >= it->amount;
		const std::int32_t refusedAmt = RefusalAmount(it->amount);

		const std::string body = fmt::format(
			"Notice of Marital Annulment\n\n"
			"On behalf of {}, the Temple of Mara claims half of your gold ({} gold) as marital settlement.\n\n"
			"Pay now to settle cleanly, or ask Maramal for 3 days to pay (missing the deadline brings hired thugs until you pay {}).\n\n"
			"Refusing is final: {} will never remarry or follow you again (even if you pay later), hired thugs will hunt you in the wilderness, "
			"and calling off the thugs later will cost {} gold (50% more).",
			it->name, it->amount, it->amount, it->name, refusedAmt);

		std::vector<std::string> buttons;
		if (canPayNow) {
			buttons.push_back(fmt::format("Pay Now ({} gold)", it->amount));
		}
		const auto cancelIdx = static_cast<std::int32_t>(buttons.size());
		buttons.push_back(fmt::format("Pay Maramal within 3 days ({} gold)", it->amount));
		buttons.push_back(fmt::format("Refuse to Pay (permanent; {} gold later)", refusedAmt));

		popupOpen_ = true;
		if (!ShowChoiceBox(body, buttons, [a_spouse, canPayNow](std::uint8_t idx) {
				Divorce::Get().HandlePopupChoice(a_spouse, canPayNow, idx);
			}, cancelIdx)) {
			popupOpen_ = false;
			logger::warn("Could not open annulment message box; defaulting to 3-day Maramal grace period");
			ConsumeOneNotice(player);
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

		// Remove the delivered notice once a choice is made so it cannot trigger a popup on a future divorce.
		ConsumeOneNotice(RE::PlayerCharacter::GetSingleton());

		// Map button index: if canPayNow -> 0=PayNow, 1=Grace3Days, 2=Refuse; else -> 0=Grace3Days, 1=Refuse.
		const int action = a_hadEnoughGold ? static_cast<int>(a_choice) : static_cast<int>(a_choice) + 1;

		if (action == 0) {
			if (!PayDebt(a_spouse, false)) {
				// Gold changed between popup open and click: fall back to 3-day grace period.
				it->state = DivorceDebt::State::kGracePeriod;
				it->deadlineDay = GameDaysPassed() + kMaramalGraceDays;
				SyncGlobal();
				Notify(fmt::format("Not enough gold right now. You have 3 days to pay {} gold to Maramal (bring the full amount, or pay via the F8 menu).", it->amount));
			}
			return;
		}
		if (action == 1) {
			it->state = DivorceDebt::State::kGracePeriod;
			it->deadlineDay = GameDaysPassed() + kMaramalGraceDays;
			SyncGlobal();
			logger::info("Annulment for {} deferred to Maramal (3 days, {} gold)", it->name, it->amount);
			Notify(fmt::format("You have 3 days to pay {} gold to Maramal (bring the full amount, or pay via the F8 menu) to settle your annulment with {}.",
				it->amount, it->name));
			return;
		}

		// Refused (explicitly clicked "Refuse to Pay")
		RefuseDebt(*it);
	}

	bool Divorce::PayDebt(RE::FormID a_spouse, bool a_viaMaramal)
	{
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
			const DivorceDebt::State prevState = it->state;
			const bool hadMarriage = it->hadMarriageFaction;
			const bool hadFollower = it->hadFollowerFaction;

			player->RemoveItem(f.gold, amount, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
			Native::PlayFormSound(Native::kGoldDownSound);
			auto* ex = RE::TESForm::LookupByID<RE::Actor>(a_spouse);
			if (ex && !ex->IsDead()) {
				ex->AddObjectToContainer(f.gold, nullptr, amount, nullptr);
			}
			const bool hadPlayerNotice = f.annulmentNote && ItemCount(player, f.annulmentNote) > 0;
			if (hadPlayerNotice) {
				ConsumeOneNotice(player);
			} else if (prevState == DivorceDebt::State::kCourierSent) {
				if (RemoveNoticeFromCourierChest()) {
					logger::info("Removed undelivered annulment notice from WICourierContainer after early payment for {}", name);
				}
			}

			debts_.erase(it);
			messengerFailCount_.erase(a_spouse);

			if (prevState == DivorceDebt::State::kDefaulted) {
				// Missed deadline (never refused): paying lifts the ban and restores pre-ban factions.
				blockedExSpouses_.erase(a_spouse);
				sffBlockedPrev_.erase(a_spouse);
				if (ex && !ex->IsDead()) {
					if (hadMarriage && Config().divorceKeepMarriageable && f.potentialMarriage) {
						SetRank(ex, f.potentialMarriage, 0);
					}
					if (hadFollower && f.potentialFollowerFaction) {
						SetRank(ex, f.potentialFollowerFaction, 0);
					}
					SetRelationshipRank(ex, Config().divorceRelationshipRank);
					Native::EvaluateSoon(a_spouse);
				}
			}
			// kRefused: keep a_spouse in blockedExSpouses_ permanently.

			SyncGlobal();

			logger::info("Annulment debt for {} ({} gold) settled (viaMaramal={}, prevState={})",
				name, amount, a_viaMaramal, static_cast<int>(prevState));
			if (prevState == DivorceDebt::State::kRefused) {
				Notify(fmt::format("The thugs are called off. {} will never take you back.", name));
			} else if (prevState == DivorceDebt::State::kDefaulted) {
				Notify(fmt::format("Paid {} gold to settle your overdue annulment with {}. The thugs are called off.", amount, name));
			} else if (a_viaMaramal) {
				Notify(fmt::format("Paid {} gold to Maramal to settle your annulment with {}.", amount, name));
			} else {
				Notify(fmt::format("Paid {} gold to settle your annulment with {}.", amount, name));
			}
		}
		Courtship::Get().RefreshGlobals();
		return true;
	}

	void Divorce::OpenMaramalSettlement()
	{
		std::scoped_lock l(lock_);
		if (popupOpen_ || !Config().divorcePenalties) return;

		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !f.gold) return;

		const std::int32_t playerGold = ItemCount(player, f.gold);
		const float now = GameDaysPassed();

		std::vector<const DivorceDebt*> payable;
		for (const auto& d : debts_) {
			payable.push_back(&d);
		}
		if (payable.empty()) {
			SyncGlobal();
			return;
		}

		std::string body = "Settle Marital Annulment\n\n";
		std::vector<RE::FormID> affordableIds;
		std::vector<std::string> buttons;
		constexpr std::size_t kMaxButtons = 8;

		for (const auto* d : payable) {
			std::string detail;
			if (d->state == DivorceDebt::State::kPendingCourier) {
				const float hrs = std::max(0.0f, (d->triggerDay - now) * 24.0f);
				detail = fmt::format("notice in ~{:.0f} h", hrs);
			} else if (d->state == DivorceDebt::State::kCourierSent) {
				detail = "notice on the way";
			} else if (d->state == DivorceDebt::State::kGracePeriod) {
				const float hrs = std::max(0.0f, (d->deadlineDay - now) * 24.0f);
				detail = fmt::format("{:.0f} h left", hrs);
			} else if (d->state == DivorceDebt::State::kDefaulted) {
				detail = "overdue - lifts ban & stops thugs";
			} else {
				detail = "refused - stops thugs only";
			}

			if (playerGold >= d->amount) {
				body += fmt::format("- {}: {} gold ({})\n", d->name, d->amount, detail);
				if (affordableIds.size() < kMaxButtons) {
					affordableIds.push_back(d->spouse);
					buttons.push_back(fmt::format("Pay {} ({} gold)", d->name, d->amount));
				}
			} else {
				body += fmt::format("- {}: {} gold ({}; need {} more)\n",
					d->name, d->amount, detail, d->amount - playerGold);
			}
		}
		body += fmt::format("\nYour gold: {}", playerGold);

		if (affordableIds.empty()) {
			SyncGlobal();
			Notify(fmt::format("You don't have enough gold to settle any open annulment (you have {} gold).", playerGold));
			return;
		}

		const auto cancelIdx = static_cast<std::int32_t>(buttons.size());
		buttons.push_back("Not right now");
		popupOpen_ = true;
		if (!ShowChoiceBox(body, buttons, [choices = std::move(affordableIds)](std::uint8_t idx) {
				Divorce::Get().HandleMaramalChoice(choices, idx);
			}, cancelIdx)) {
			popupOpen_ = false;
			Notify("Could not open the annulment menu. You can settle in the F8 menu.");
		}
	}

	void Divorce::HandleMaramalChoice(std::vector<RE::FormID> a_choices, std::uint8_t a_idx)
	{
		{
			std::scoped_lock l(lock_);
			popupOpen_ = false;
		}
		if (a_idx < a_choices.size()) {
			PayDebt(a_choices[a_idx], true);
		}
	}

	void Divorce::ApplyExSpouseLockout(RE::FormID a_ref, bool a_notifySff)
	{
		auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_ref);
		if (!actor || actor->IsDead()) return;
		auto& f = Forms::Get();

		// Properly dismiss active followers before stripping factions.
		const bool sffManaged = f.sffManaged && FactionRank(actor, f.sffManaged) >= 0;
		if (sffManaged) {
			if (a_notifySff) {
				Notify(fmt::format("{} is managed by Slop Follower Framework - dismiss them in SFF to part ways.",
					actor->GetDisplayFullName()));
			}
		} else if (f.dialogueFollowerQuest) {
			if (auto* alias = FindRefAlias(f.dialogueFollowerQuest, "Follower");
				alias && alias->GetActorReference() == actor) {
				Papyrus::CallMethod(f.dialogueFollowerQuest, "DialogueFollowerScript", "DismissFollower", 0, 0);
				logger::info("Dismissed vanilla follower {} [{:08X}] via DialogueFollowerScript.DismissFollower(0, 0)",
					actor->GetDisplayFullName(), a_ref);
			}
		}

		if (f.potentialMarriage) SetRank(actor, f.potentialMarriage, -1);
		if (f.potentialFollowerFaction) SetRank(actor, f.potentialFollowerFaction, -1);
		if (!sffManaged) {
			if (auto* cf = RE::TESForm::LookupByID<RE::TESFaction>(Forms::Vanilla::CurrentFollowerFaction)) {
				if (FactionRank(actor, cf) >= 0) {
					SetRank(actor, cf, -1);
					if (auto* avo = actor->AsActorValueOwner()) avo->SetActorValue(RE::ActorValue::kWaitingForPlayer, 0.0f);
				}
			}
		}
		Native::EvaluateSoon(a_ref);
	}

	void Divorce::DefaultDebt(DivorceDebt& a_d)
	{
		auto& f = Forms::Get();
		if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_d.spouse); actor && !actor->IsDead()) {
			a_d.hadMarriageFaction = f.potentialMarriage && FactionRank(actor, f.potentialMarriage) >= 0;
			a_d.hadFollowerFaction = f.potentialFollowerFaction && FactionRank(actor, f.potentialFollowerFaction) >= 0;
			SetRelationshipRank(actor, -2);
		}
		a_d.state = DivorceDebt::State::kDefaulted;
		const float intervalDays = std::max(Config().divorceThugIntervalHours, 6.0f) / 24.0f;
		a_d.nextThugDay = GameDaysPassed() + std::min(intervalDays, 0.5f);
		blockedExSpouses_.insert(a_d.spouse);
		if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_d.spouse); actor && !actor->IsDead() && f.sffManaged && FactionRank(actor, f.sffManaged) >= 0) {
			sffBlockedPrev_.insert(a_d.spouse);
		}

		ApplyExSpouseLockout(a_d.spouse, true);
		SyncGlobal();

		logger::info("Annulment for {} [{:08X}] overdue ({} gold): ex-spouse barred until paid and thugs scheduled",
			a_d.name, a_d.spouse, a_d.amount);
		Notify(fmt::format("Your annulment with {} ({} gold) is overdue. Expect hired thugs in the wilderness until you pay Maramal (or via the F8 menu).",
			a_d.name, a_d.amount));
	}

	void Divorce::RefuseDebt(DivorceDebt& a_d)
	{
		auto& f = Forms::Get();
		if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_d.spouse); actor && !actor->IsDead()) {
			a_d.hadMarriageFaction = f.potentialMarriage && FactionRank(actor, f.potentialMarriage) >= 0;
			a_d.hadFollowerFaction = f.potentialFollowerFaction && FactionRank(actor, f.potentialFollowerFaction) >= 0;
			SetRelationshipRank(actor, -2);
		}
		a_d.amount = RefusalAmount(a_d.amount);
		a_d.state = DivorceDebt::State::kRefused;
		const float intervalDays = std::max(Config().divorceThugIntervalHours, 6.0f) / 24.0f;
		a_d.nextThugDay = GameDaysPassed() + std::min(intervalDays, 0.5f);
		blockedExSpouses_.insert(a_d.spouse);
		if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_d.spouse); actor && !actor->IsDead() && f.sffManaged && FactionRank(actor, f.sffManaged) >= 0) {
			sffBlockedPrev_.insert(a_d.spouse);
		}

		ApplyExSpouseLockout(a_d.spouse, true);
		SyncGlobal();

		logger::info("Annulment for {} [{:08X}] refused (raised to {} gold): permanently barred and thugs scheduled",
			a_d.name, a_d.spouse, a_d.amount);
		Notify(fmt::format("You refused your annulment with {}. They will never take you back, and calling off the thugs now costs {} gold.",
			a_d.name, a_d.amount));
	}

	bool Divorce::IsWildernessSafeForThugs(RE::PlayerCharacter* a_player) const
	{
		if (!a_player || PlayerBusy() || a_player->IsInCombat() || a_player->IsInMidair()) return false;
		if (Courtship::Get().IsWeddingActive()) return false;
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
		logger::info("Spawned {} hired thug(s) in the wilderness for unpaid annulment with {} ({} gold)",
			spawned, a_d.name, a_d.amount);
		if (spawned > 0) {
			Notify(fmt::format("Hired thugs sent by {} have caught up with you!", a_d.name));
		}
	}

	void Divorce::OnActorDeath(RE::Actor* a_victim, RE::Actor* a_killer)
	{
		if (!a_victim) return;
		const auto id = a_victim->GetFormID();
		bool cleared = false;
		{
			std::scoped_lock l(lock_);
			auto it = std::ranges::find_if(debts_, [id](const DivorceDebt& d) { return d.spouse == id; });
			if (it == debts_.end()) return;

			const std::string name = it->name;
			const std::int32_t amount = it->amount;
			if (it->state == DivorceDebt::State::kCourierSent) RemoveNoticeFromCourierChest();
			debts_.erase(it);
			messengerFailCount_.erase(id);
			SyncGlobal();
			cleared = true;

			if (!Config().divorcePenalties) {
				logger::info("Ex-spouse {} [{:08X}] died while divorce penalties are off: cleared annulment debt without bounty", name, id);
			} else if (a_killer && a_killer->IsPlayerRef()) {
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
		if (cleared) Courtship::Get().RefreshGlobals();
	}

	void Divorce::Update(float a_dt)
	{
		std::scoped_lock l(lock_);
		RefreshEstimatedPenalty();
		const float now = GameDaysPassed();
		const float dt = std::clamp(a_dt, 0.0f, 2.0f);

		if (!Config().divorcePenalties) {
			if (debts_.empty()) {
				pausedAtDay_ = -1.0f;
			} else if (pausedAtDay_ < 0.0f) {
				pausedAtDay_ = now;
			} else {
				const float delta = now - pausedAtDay_;
				if (delta > 0.0f) {
					for (auto& d : debts_) {
						if (d.triggerDay > 0.0f) d.triggerDay += delta;
						if (d.deadlineDay > 0.0f) d.deadlineDay += delta;
						if (d.nextThugDay > 0.0f) d.nextThugDay += delta;
					}
					pausedAtDay_ = now;
				} else if (delta < 0.0f) {
					pausedAtDay_ = now;
				}
			}
			SyncGlobal();
			if (messengerPhase_ != MessengerPhase::kIdle) {
				TickMessenger(RE::PlayerCharacter::GetSingleton(), dt);
			}
			return;
		}

		// Shift open deadlines by any remaining fraction since the last paused tick.
		if (pausedAtDay_ >= 0.0f) {
			const float delta = std::max(0.0f, now - pausedAtDay_);
			pausedAtDay_ = -1.0f;
			if (delta > 0.0f) {
				for (auto& d : debts_) {
					if (d.triggerDay > 0.0f) d.triggerDay += delta;
					if (d.deadlineDay > 0.0f) d.deadlineDay += delta;
					if (d.nextThugDay > 0.0f) d.nextThugDay += delta;
				}
			}
			logger::info("Divorce penalties resumed");
		}

		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();

		// Monitor barred ex-spouses managed by SFF: remind periodically while still managed,
		// and immediately reapply lockout as soon as SFF dismisses them.
		if (f.sffManaged && !blockedExSpouses_.empty()) {
			std::string stillManagedName;
			for (auto id : blockedExSpouses_) {
				auto* ex = RE::TESForm::LookupByID<RE::Actor>(id);
				if (!ex || ex->IsDead()) {
					sffBlockedPrev_.erase(id);
					continue;
				}
				const bool managed = FactionRank(ex, f.sffManaged) >= 0;
				if (managed) {
					sffBlockedPrev_.insert(id);
					if (stillManagedName.empty()) stillManagedName = ex->GetDisplayFullName();
				} else if (sffBlockedPrev_.erase(id) > 0) {
					logger::info("Barred ex-spouse {} [{:08X}] left SFF: reapplying lockout immediately",
						ex->GetDisplayFullName(), id);
					ApplyExSpouseLockout(id, false);
				}
			}
			if (!stillManagedName.empty()) {
				if (++sffRemindTicks_ >= 120 && !PlayerBusy()) {
					sffRemindTicks_ = 0;
					Notify(fmt::format("{} is barred from following you - dismiss them in Slop Follower Framework to part ways.",
						stillManagedName));
				}
			} else {
				sffRemindTicks_ = 0;
			}
		}

		if (messengerCooldown_ > 0.0f) {
			messengerCooldown_ = std::max(0.0f, messengerCooldown_ - dt);
		}

		if (messengerPhase_ != MessengerPhase::kIdle) {
			TickMessenger(player, dt);
		}

		if (debts_.empty()) {
			SyncGlobal();
			return;
		}

		// Clear debts whose ex-spouse died while unloaded (loaded actors are handled by DeathSink so bounties are never missed).
		bool clearedUnloadedDead = false;
		for (auto it = debts_.begin(); it != debts_.end();) {
			if (auto* ex = RE::TESForm::LookupByID<RE::Actor>(it->spouse); ex && ex->IsDead() && !ex->Is3DLoaded()) {
				logger::info("Unloaded ex-spouse {} [{:08X}] found dead during tick: clearing annulment debt", it->name, it->spouse);
				if (it->state == DivorceDebt::State::kCourierSent) RemoveNoticeFromCourierChest();
				messengerFailCount_.erase(it->spouse);
				it = debts_.erase(it);
				clearedUnloadedDead = true;
			} else {
				++it;
			}
		}
		if (clearedUnloadedDead) {
			Later(10ms, []() { Courtship::Get().RefreshGlobals(); });
		}

		bool spawnedThisTick = false;
		const float intervalDays = std::max(Config().divorceThugIntervalHours, 6.0f) / 24.0f;

		for (auto& d : debts_) {
			switch (d.state) {
			case DivorceDebt::State::kPendingCourier:
				if (auto fcIt = messengerFailCount_.find(d.spouse);
				    fcIt != messengerFailCount_.end() && fcIt->second >= kMessengerMaxAttempts) {
					if (!popupOpen_ && IsDirectDeliverySafe(player)) {
						messengerFailCount_.erase(fcIt);
						DeliverNoticeDirect(player, d, "messenger exceeded retry cap");
					}
				} else if (now >= d.triggerDay && messengerPhase_ == MessengerPhase::kIdle &&
				           messengerCooldown_ <= 0.0f && !popupOpen_ && IsSettlementOutdoorsSafe(player)) {
					const auto res = SpawnMessenger(d);
					if (res == SpawnResult::kDeferred) {
						messengerCooldown_ = kMessengerDeferCooldown;
					} else if (res == SpawnResult::kFailed) {
						messengerCooldown_ = kMessengerRetryCooldown;
						if (++messengerFailCount_[d.spouse] >= kMessengerMaxAttempts && IsDirectDeliverySafe(player)) {
							messengerFailCount_.erase(d.spouse);
							DeliverNoticeDirect(player, d, "messenger spawn failed");
						}
					}
				}
				break;
			case DivorceDebt::State::kCourierSent:
				// If the player already has the notice in inventory (e.g. saved mid-delivery), show popup.
				if (!popupOpen_ && player && f.annulmentNote && ItemCount(player, f.annulmentNote) > 0 && !PlayerBusy()) {
					ShowAnnulmentPopup(d.spouse);
				} else if (messengerPhase_ == MessengerPhase::kIdle && !popupOpen_ && pendingPopupSpouse_ != d.spouse &&
				           player && (!f.annulmentNote || ItemCount(player, f.annulmentNote) == 0)) {
					// No active messenger and no note in inventory: hand back to messenger queue.
					d.state = DivorceDebt::State::kPendingCourier;
				}
				break;
			case DivorceDebt::State::kGracePeriod:
				if (now >= d.deadlineDay) {
					DefaultDebt(d);
				}
				break;
			case DivorceDebt::State::kDefaulted:
			case DivorceDebt::State::kRefused:
				if (now >= d.nextThugDay && IsWildernessSafeForThugs(player)) {
					if (!spawnedThisTick) {
						SpawnWildernessThugs(d);
						d.nextThugDay = now + intervalDays;
						spawnedThisTick = true;
					} else {
						// Stagger additional unpaid debts so two ex-spouses never ambush in the same moment.
						d.nextThugDay = now + (1.0f / 24.0f);
					}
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

	bool Divorce::HasOpenDebt() const
	{
		if (!Config().divorcePenalties) return false;
		std::scoped_lock l(lock_);
		return !debts_.empty();
	}

	std::int32_t Divorce::EstimatedPenalty() const
	{
		return estimatedPenalty_.load(std::memory_order_relaxed);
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
			a_intfc->WriteRecordData(static_cast<std::uint8_t>(d.hadMarriageFaction ? 1 : 0));
			a_intfc->WriteRecordData(static_cast<std::uint8_t>(d.hadFollowerFaction ? 1 : 0));
		}
		a_intfc->WriteRecordData(static_cast<std::uint32_t>(blockedExSpouses_.size()));
		for (auto id : blockedExSpouses_) {
			a_intfc->WriteRecordData(id);
		}
		a_intfc->WriteRecordData(messengerRef_);
		a_intfc->WriteRecordData(leaveMarkerRef_);
	}

	void Divorce::Load(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version)
	{
		std::scoped_lock l(lock_);
		Revert();
		if (a_version != 1 && a_version != 2 && a_version != 3) return;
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
			if (a_version >= 2) {
				std::uint8_t hadM = 0, hadF = 0;
				a_intfc->ReadRecordData(hadM);
				a_intfc->ReadRecordData(hadF);
				d.hadMarriageFaction = hadM != 0;
				d.hadFollowerFaction = hadF != 0;
			}
			if (const auto id = resolve(raw)) {
				d.spouse = id;
				// v1 stored only states 0..3; v1 kDefaulted (3) maps to missed-deadline kDefaulted.
				const std::int32_t maxSt = a_version >= 2 ? 4 : 3;
				d.state = static_cast<DivorceDebt::State>(std::clamp(st, 0, maxSt));
				debts_.push_back(std::move(d));
			}
		}
		a_intfc->ReadRecordData(n);
		for (std::uint32_t i = 0; i < n && i < 1024; ++i) {
			RE::FormID raw = 0;
			a_intfc->ReadRecordData(raw);
			if (const auto id = resolve(raw)) blockedExSpouses_.insert(id);
		}
		if (a_version >= 3) {
			RE::FormID rawMsg = 0, rawMk = 0;
			a_intfc->ReadRecordData(rawMsg);
			a_intfc->ReadRecordData(rawMk);
			messengerRef_ = resolve(rawMsg);
			leaveMarkerRef_ = resolve(rawMk);
		}
	}

	void Divorce::Revert()
	{
		std::scoped_lock l(lock_);
		debts_.clear();
		blockedExSpouses_.clear();
		sffBlockedPrev_.clear();
		pausedAtDay_ = -1.0f;
		sffRemindTicks_ = 0;
		popupOpen_ = false;
		pendingPopupSpouse_ = 0;
		messengerPhase_ = MessengerPhase::kIdle;
		messengerRef_ = 0;
		leaveMarkerRef_ = 0;
		messengerSpouse_ = 0;
		messengerElapsed_ = 0.0f;
		messengerCooldown_ = 0.0f;
		messengerReevalAccum_ = 0.0f;
		messengerLeaveApplied_ = false;
		messengerLeaveRetryAccum_ = 0.0f;
		messengerLeaveLastPos_ = {};
		messengerLeaveHasPos_ = false;
		messengerFailCount_.clear();
	}
}
