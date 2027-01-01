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
		constexpr float kMessengerLoadGrace = 10.0f;         // seconds after spawning to allow 3D to load before retrying
		constexpr float kMessengerRetryCooldown = 60.0f;     // seconds before retrying courier spawn after an evasion
		constexpr float kMessengerLoadRetryCooldown = 15.0f; // seconds before retrying if 3D failed to load (not an evasion)
		constexpr float kMessengerDeferCooldown = 5.0f;      // seconds before retrying spawn when no valid hidden ground spot is found
		constexpr float kMessengerMinSpawnDist = 700.0f;     // minimum horizontal distance from player
		constexpr float kMessengerMaxZDelta = 80.0f;         // max vertical delta from player Z (no roofs/stalls/balconies)
		constexpr int   kMessengerMaxAttempts = 3;           // real evaded delivery attempts before abandoning courier
		constexpr int   kPopupMaxAttempts = 3;               // failed popup open attempts before directing player to F8
		constexpr float kMessengerApproachTimeout = 90.0f;   // seconds before counting an approach evasion
		constexpr float kMessengerLeaveTimeout = 75.0f;      // hard safety-net timeout (seconds) before despawning leaving courier
		constexpr float kMaramalGraceDays = 3.0f;            // 3 in-game days to pay Maramal after insufficient gold
		constexpr std::int32_t kMinDebtGold = 100;           // floor if recorded/current gold < 200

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

		bool IsInCameraView(const RE::NiPoint3& a_point, const RE::PlayerCharacter* a_player, float a_extraMarginDeg = 18.0f)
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

		enum class CandidateReject
		{
			kAccepted = 0,
			kTooClose,
			kInView,
			kNoGround,
			kZDelta,
			kLowHeadroom,
		};

		// Strict ground-only probe for courier spawning:
		// - Starts downward ray at playerZ + 90 (avoids roofs, walls, balconies, and stalls)
		// - Rejects any surface whose Z differs from playerZ by more than kMessengerMaxZDelta
		// - Verifies 110 units of clear headroom above the surface
		// - Strictly rejects any spot inside the player's camera view
		CandidateReject ProbeCourierGround(RE::TESObjectCELL* a_cell, const RE::PlayerCharacter* a_player,
			const RE::NiPoint3& a_origin, const RE::NiPoint3& a_candidate, RE::NiPoint3& a_outPos)
		{
			RE::NiPoint3 pos = a_candidate;
			bool gotGround = false;

			if (auto* world = a_cell ? a_cell->GetbhkWorld() : nullptr) {
				RE::BSReadLockGuard lock(world->worldLock);
				const float scale = RE::bhkWorld::GetWorldScale();
				const auto filter = static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);

				// Horizontal wall clearance ray at waist height (+55)
				const RE::NiPoint3 hDelta{ a_candidate.x - a_origin.x, a_candidate.y - a_origin.y, 0.0f };
				const float hLen = hDelta.Length();
				if (hLen > 10.0f) {
					const RE::NiPoint3 hFrom{ a_origin.x, a_origin.y, a_origin.z + 55.0f };
					const RE::NiPoint3 hTo{ a_candidate.x, a_candidate.y, a_origin.z + 55.0f };
					RE::bhkPickData hPick;
					hPick.rayInput.from = hFrom * scale;
					hPick.rayInput.to = hTo * scale;
					hPick.rayInput.filterInfo = filter;
					hPick.ray = (hTo - hFrom) * scale;
					if (world->PickObject(hPick) && hPick.rayOutput.HasHit() && hPick.rayOutput.hitFraction < 0.95f) {
						const float safeFrac = std::max(0.0f, hPick.rayOutput.hitFraction - (50.0f / hLen));
						pos.x = a_origin.x + hDelta.x * safeFrac;
						pos.y = a_origin.y + hDelta.y * safeFrac;
					}
				}

				const float dist2D = std::hypot(pos.x - a_origin.x, pos.y - a_origin.y);
				if (dist2D < kMessengerMinSpawnDist) {
					return CandidateReject::kTooClose;
				}

				// Downward ground ray from playerZ + 90 down to playerZ - 120
				const float topZ = a_origin.z + 90.0f;
				const float botZ = a_origin.z - 120.0f;
				const RE::NiPoint3 vFrom{ pos.x, pos.y, topZ };
				const RE::NiPoint3 vTo{ pos.x, pos.y, botZ };
				RE::bhkPickData vPick;
				vPick.rayInput.from = vFrom * scale;
				vPick.rayInput.to = vTo * scale;
				vPick.rayInput.filterInfo = filter;
				vPick.ray = (vTo - vFrom) * scale;
				if (world->PickObject(vPick) && vPick.rayOutput.HasHit()) {
					pos.z = topZ + (botZ - topZ) * vPick.rayOutput.hitFraction;
					gotGround = true;

					// Verify clear headroom above the hit point so we don't spawn inside/under a stall or low ledge.
					const RE::NiPoint3 cFrom{ pos.x, pos.y, pos.z + 12.0f };
					const RE::NiPoint3 cTo{ pos.x, pos.y, pos.z + 125.0f };
					RE::bhkPickData cPick;
					cPick.rayInput.from = cFrom * scale;
					cPick.rayInput.to = cTo * scale;
					cPick.rayInput.filterInfo = filter;
					cPick.ray = (cTo - cFrom) * scale;
					if (world->PickObject(cPick) && cPick.rayOutput.HasHit()) {
						return CandidateReject::kLowHeadroom;
					}
				}
			}

			if (!gotGround) {
				const float dist2D = std::hypot(pos.x - a_origin.x, pos.y - a_origin.y);
				if (dist2D < kMessengerMinSpawnDist) {
					return CandidateReject::kTooClose;
				}
				if (!a_cell || !a_cell->IsInteriorCell()) {
					if (auto* tes = RE::TES::GetSingleton()) {
						float landZ = 0.0f;
						if (tes->GetLandHeight(pos, landZ)) {
							pos.z = landZ;
							gotGround = true;
						}
					}
				}
			}

			if (!gotGround) {
				return CandidateReject::kNoGround;
			}
			if (std::abs(pos.z - a_origin.z) > kMessengerMaxZDelta) {
				return CandidateReject::kZDelta;
			}
			if (IsInCameraView(pos, a_player, 18.0f)) {
				return CandidateReject::kInView;
			}
			a_outPos = pos;
			return CandidateReject::kAccepted;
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

		// Route message boxes through Skyrim's native MessageBoxData::QueueMessage with every field explicitly initialized.
		// unk38 = 25 (kInGameMessage), unk48 = 10 (MessageBoxMenu depth layer), unk4C = 0 (optionIndexOffset).
		bool ShowChoiceBox(const std::string& a_body, const std::vector<std::string>& a_buttons,
			std::function<void(std::uint8_t)> a_cb, std::int32_t a_cancelOption = -1)
		{
			auto* factory = RE::MessageDataFactoryManager::GetSingleton();
			auto* uiStr = RE::InterfaceStrings::GetSingleton();
			if (!factory || !uiStr) return false;
			auto* creator = factory->GetCreator<RE::MessageBoxData>(uiStr->messageBoxData);
			auto* data = creator ? creator->Create() : nullptr;
			if (!data) return false;

			data->bodyText = a_body;
			data->buttonText.clear();
			for (const auto& b : a_buttons) {
				data->buttonText.push_back(b.c_str());
			}
			data->unk38 = 25;              // message type (kInGameMessage = 25)
			data->unk3C = a_cancelOption;  // cancelOptionIndex (-1 = non-cancellable)
			data->callback = RE::make_smart<PopupCallback>(std::move(a_cb));
			data->unk48 = 10;              // menuDepth (normal MessageBoxMenu layer = 10)
			data->unk4C = 0;               // optionIndexOffset (button offset: 0 -> button 0 = 0, button 1 = 1)
			data->unk4D = 0;               // useHtml
			data->unk4E = 0;               // verticalButtons
			data->unk4F = 0;               // isCancellable
			data->QueueMessage();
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

	std::int32_t Divorce::ComputePenaltyForGold(std::int32_t a_arrangementGold) const
	{
		if (a_arrangementGold >= 0) {
			return std::max<std::int32_t>(a_arrangementGold / 2, kMinDebtGold);
		}
		return EstimatedPenalty();
	}

	std::string Divorce::DebtBlockSummary() const
	{
		std::scoped_lock l(lock_);
		if (debts_.empty()) return {};
		const auto& d = debts_.front();
		if (debts_.size() == 1) {
			return fmt::format("You have an unpaid marital annulment for {} ({} gold). Pay Maramal in Riften (or via the F8 menu) to proceed.",
				d.name, d.amount);
		}
		return fmt::format("You have {} unpaid marital annulments (including {} for {} gold). Pay Maramal in Riften (or via the F8 menu) to proceed.",
			debts_.size(), d.name, d.amount);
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
		logger::info("Migrated {} legacy annulment notice(s) out of WICourierContainer", count);
	}

	void Divorce::CleanupMessenger()
	{
		auto& f = Forms::Get();
		if (f.messengerQuest) {
			if (auto* al = MessengerAliasByID(f.messengerQuest, 0)) Papyrus::CallAliasMethod(al, "ReferenceAlias", "Clear");
			if (auto* al = MessengerAliasByID(f.messengerQuest, 1)) Papyrus::CallAliasMethod(al, "ReferenceAlias", "Clear");
			if (Running(f.messengerQuest)) {
				Papyrus::CallMethod(f.messengerQuest, "Quest", "SetStage", 30);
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
		messengerSpawnPos_ = {};
		messengerEverLoaded_ = false;
		messengerSnappedOnLoad_ = false;
		messengerTalkedToPlayer_ = false;
		messengerGreeted_ = false;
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
			logger::warn("Cannot spawn annulment courier: missing forms");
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

		// Farther-away candidates strictly behind/flanking the camera view
		const RE::NiPoint3 candidates[] = {
			ppos + back * 1300.0f,
			ppos + back * 1150.0f + right * 550.0f,
			ppos + back * 1150.0f - right * 550.0f,
			ppos + back * 1000.0f,
			ppos + back * 900.0f + right * 750.0f,
			ppos + back * 900.0f - right * 750.0f,
			ppos + back * 800.0f,
			ppos + right * 1050.0f + back * 300.0f,
			ppos - right * 1050.0f + back * 300.0f,
		};

		RE::NiPoint3 spawnPos{};
		bool found = false;
		int rejClose = 0, rejView = 0, rejGround = 0, rejZ = 0, rejHead = 0;

		for (const auto& c : candidates) {
			RE::NiPoint3 probed{};
			const auto res = ProbeCourierGround(cell, player, ppos, c, probed);
			switch (res) {
			case CandidateReject::kAccepted:
				spawnPos = probed;
				found = true;
				break;
			case CandidateReject::kTooClose:    ++rejClose; break;
			case CandidateReject::kInView:      ++rejView; break;
			case CandidateReject::kNoGround:    ++rejGround; break;
			case CandidateReject::kZDelta:      ++rejZ; break;
			case CandidateReject::kLowHeadroom: ++rejHead; break;
			}
			if (found) break;
		}

		if (!found) {
			logger::info("Courier spawn deferred for {}: no valid hidden ground spot (rejected: close={}, inView={}, noGround={}, zDelta={}, lowHeadroom={}); retrying in {:.0f}s",
				a_d.name, rejClose, rejView, rejGround, rejZ, rejHead, kMessengerDeferCooldown);
			return SpawnResult::kDeferred;
		}

		auto markerPtr = player->PlaceObjectAtMe(xmarker, false);
		if (!markerPtr) return SpawnResult::kDeferred;
		markerPtr->SetPosition(spawnPos);

		auto msgPtr = markerPtr->PlaceObjectAtMe(f.messengerNPC, false);
		auto* msgActor = msgPtr ? msgPtr->As<RE::Actor>() : nullptr;
		if (!msgActor) {
			markerPtr->Disable();
			markerPtr->SetDelete(true);
			return SpawnResult::kDeferred;
		}
		msgActor->SetPosition(spawnPos, true);

		messengerRef_ = msgActor->GetFormID();
		leaveMarkerRef_ = markerPtr->GetFormID();
		messengerSpouse_ = a_d.spouse;
		messengerSpawnPos_ = spawnPos;
		messengerEverLoaded_ = msgActor->Is3DLoaded();
		messengerSnappedOnLoad_ = messengerEverLoaded_;
		messengerTalkedToPlayer_ = false;
		messengerGreeted_ = false;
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
		const RE::NiPoint3 groundSnap = spawnPos;
		Later(250ms, [msgID, mkID, groundSnap]() {
			auto& f2 = Forms::Get();
			if (!f2.messengerQuest) return;
			auto* m = RE::TESForm::LookupByID<RE::Actor>(msgID);
			auto* mk = RE::TESForm::LookupByID<RE::TESObjectREFR>(mkID);
			if (!m || !mk) return;
			if (m->Is3DLoaded()) {
				m->SetPosition(groundSnap, true);
			}
			if (auto* al0 = MessengerAliasByID(f2.messengerQuest, 0)) Papyrus::CallAliasMethod(al0, "ReferenceAlias", "ForceRefTo", m);
			if (auto* al1 = MessengerAliasByID(f2.messengerQuest, 1)) Papyrus::CallAliasMethod(al1, "ReferenceAlias", "ForceRefTo", mk);
			Papyrus::CallMethod(f2.messengerQuest, "Quest", "SetStage", 0);
			m->EvaluatePackage(true, false);
			Native::EvaluateSoon(msgID);
		});

		const float dist2D = std::hypot(spawnPos.x - ppos.x, spawnPos.y - ppos.y);
		const float zDelta = spawnPos.z - ppos.z;
		logger::info("Courier spawned [{:08X}] for {} ({} gold) at ({:.0f}, {:.0f}, {:.0f}), dist={:.0f}, zDelta={:+.1f} (attempt {}/{})",
			messengerRef_, a_d.name, a_d.amount, spawnPos.x, spawnPos.y, spawnPos.z, dist2D, zDelta,
			a_d.evasionCount + 1, kMessengerMaxAttempts);
		return SpawnResult::kSpawned;
	}

	void Divorce::DeliverAnnulmentNotice(DivorceDebt& a_d, bool a_skipped)
	{
		auto& f = Forms::Get();
		auto* player = RE::PlayerCharacter::GetSingleton();

		if (a_skipped) {
			logger::info("Courier force-greet skipped / dialogue exited early for {} ({} gold)", a_d.name, a_d.amount);
		}

		if (f.messengerQuest) {
			Papyrus::CallMethod(f.messengerQuest, "Quest", "SetStage", 10);
		}
		messengerPhase_ = MessengerPhase::kWaitingForChoice;
		messengerElapsed_ = 0.0f;
		messengerReevalAccum_ = 0.0f;
		a_d.state = DivorceDebt::State::kAwaitingChoice;
		a_d.deadlineDay = 0.0f;
		popupAbortedSpouses_.erase(a_d.spouse);

		if (player && f.annulmentNote) {
			player->AddObjectToContainer(f.annulmentNote, nullptr, 1, nullptr);
			Native::PlayPickupSound(f.annulmentNote);
			RE::DebugNotification("Notice of Marital Annulment Added");
			logger::info("Notice added to player inventory for {} ({} gold)", a_d.name, a_d.amount);
		} else {
			logger::warn("Could not add Notice of Marital Annulment (player={}, form={})",
				player != nullptr, f.annulmentNote != nullptr);
		}
	}

	void Divorce::OnDialogueOpened(RE::FormID a_speaker)
	{
		std::scoped_lock l(lock_);
		if (messengerRef_ != 0 && a_speaker == messengerRef_ && messengerPhase_ == MessengerPhase::kApproaching) {
			messengerTalkedToPlayer_ = true;
		}
	}

	void Divorce::OnMessengerGreeted(RE::Actor* a_speaker)
	{
		std::scoped_lock l(lock_);
		if (messengerPhase_ != MessengerPhase::kApproaching) return;
		if (!a_speaker || a_speaker->GetFormID() != messengerRef_) return;
		if (messengerGreeted_) return;

		messengerGreeted_ = true;
		messengerTalkedToPlayer_ = true;
		if (auto* q = Forms::Get().messengerQuest) {
			Papyrus::CallMethod(q, "Quest", "SetStage", 10);
		}
		auto it = std::ranges::find_if(debts_, [sp = messengerSpouse_](const DivorceDebt& d) {
			return d.spouse == sp && d.state == DivorceDebt::State::kCourierSent;
		});
		if (it != debts_.end()) {
			logger::info("Courier force-greet line spoken for {} ({} gold)", it->name, it->amount);
		}
	}

	void Divorce::OnDialogueClosed()
	{
		RE::FormID openPopupFor = 0;
		{
			std::scoped_lock l(lock_);
			if (messengerPhase_ == MessengerPhase::kApproaching && (messengerGreeted_ || messengerTalkedToPlayer_)) {
				const bool skipped = !messengerGreeted_;
				auto it = std::ranges::find_if(debts_, [sp = messengerSpouse_](const DivorceDebt& d) {
					return d.spouse == sp && d.state == DivorceDebt::State::kCourierSent;
				});
				if (it != debts_.end()) {
					DeliverAnnulmentNotice(*it, skipped);
				}
			}
			messengerTalkedToPlayer_ = false;
			messengerGreeted_ = false;

			if (messengerPhase_ == MessengerPhase::kWaitingForChoice && !popupOpen_ && Config().divorcePenalties) {
				auto it = std::ranges::find_if(debts_, [sp = messengerSpouse_](const DivorceDebt& d) {
					return d.spouse == sp && d.state == DivorceDebt::State::kAwaitingChoice;
				});
				if (it != debts_.end() && !popupAbortedSpouses_.contains(it->spouse)) {
					openPopupFor = it->spouse;
				}
			}
		}
		if (openPopupFor) {
			// Immediately open popup upon DialogueMenu closing (no gap to walk off).
			ShowAnnulmentPopup(openPopupFor);
		}
	}

	void Divorce::StartCourierLeaving()
	{
		if (messengerPhase_ != MessengerPhase::kWaitingForChoice && messengerPhase_ != MessengerPhase::kApproaching) {
			return;
		}
		auto& f = Forms::Get();
		if (f.messengerQuest) {
			Papyrus::CallMethod(f.messengerQuest, "Quest", "SetStage", 20);
		}
		messengerPhase_ = MessengerPhase::kLeaving;
		messengerElapsed_ = 0.0f;
		messengerReevalAccum_ = 0.0f;
		messengerLeaveApplied_ = false;
		messengerLeaveRetryAccum_ = 0.0f;
		messengerLeaveLastPos_ = {};
		messengerLeaveHasPos_ = false;

		if (auto* msg = messengerRef_ ? RE::TESForm::LookupByID<RE::Actor>(messengerRef_) : nullptr;
			msg && msg->Is3DLoaded() && !msg->IsDead()) {
			if (f.messengerByeTopic) {
				Papyrus::CallMethod(msg, "ObjectReference", "Say", f.messengerByeTopic, static_cast<RE::Actor*>(nullptr), false);
			}
			msg->EvaluatePackage(true, false);
			Native::EvaluateSoon(messengerRef_);
		}
		logger::info("Courier [{:08X}] leaving after choice", messengerRef_);
	}

	void Divorce::RecordCourierEvasion(DivorceDebt& a_d, const char* a_reason)
	{
		++a_d.evasionCount;
		logger::info("Courier evasion count incremented ({}/{}) for {} (reason: {})",
			a_d.evasionCount, kMessengerMaxAttempts, a_d.name, a_reason);

		if (a_d.evasionCount >= kMessengerMaxAttempts) {
			a_d.state = DivorceDebt::State::kCourierAbandoned;
			a_d.deadlineDay = 0.0f;
			logger::info("Courier permanently abandoned for {} ({} gold); settle with Maramal or F8",
				a_d.name, a_d.amount);
			CleanupMessenger();
			SyncGlobal();
			Notify(fmt::format("The courier could not reach you. Settle your annulment for {} ({} gold) with Maramal in Riften or in the F8 menu.",
				a_d.name, a_d.amount));
		} else {
			a_d.state = DivorceDebt::State::kPendingCourier;
			messengerCooldown_ = kMessengerRetryCooldown;
			CleanupMessenger();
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
		if (loaded) {
			messengerEverLoaded_ = true;
			if (!messengerSnappedOnLoad_) {
				messengerSnappedOnLoad_ = true;
				msg->SetPosition(messengerSpawnPos_, true);
			}
		}
		const bool inView = loaded && !playerIndoors && IsInCameraView(msg->GetPosition(), a_player, 12.0f);

		if (messengerPhase_ == MessengerPhase::kWaitingForChoice) {
			// Stay put while the popup is open / awaiting player's Pay or Refuse decision.
			auto it = std::ranges::find_if(debts_, [sp = messengerSpouse_](const DivorceDebt& d) {
				return d.spouse == sp && d.state == DivorceDebt::State::kAwaitingChoice;
			});
			if (it == debts_.end() || !Config().divorcePenalties) {
				StartCourierLeaving();
				return;
			}
			if (!msg || !loaded || playerIndoors || dist > 3500.0f) {
				CleanupMessenger();
			}
			return;
		}

		if (messengerPhase_ == MessengerPhase::kLeaving) {
			if (!msg || !loaded || playerIndoors) {
				logger::info("Despawning departing courier (dist={:.0f}, elapsed={:.0f}s, inView={})",
					dist, messengerElapsed_, inView);
				CleanupMessenger();
				return;
			}

			auto* ui = RE::UI::GetSingleton();
			if (!ui || !ui->GameIsPaused()) {
				messengerElapsed_ += a_dt;
			}

			const bool dialogueMenuOpen = ui && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
			if (dialogueMenuOpen) {
				if (messengerElapsed_ >= kMessengerLeaveTimeout) {
					logger::info("Despawning departing courier (timeout while dialogue open)");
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
					if (auto* q = Forms::Get().messengerQuest; q && q->GetCurrentStageID() < 20) {
						Papyrus::CallMethod(q, "Quest", "SetStage", 20);
					}
					msg->EvaluatePackage(true, false);
					Native::EvaluateSoon(messengerRef_);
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
							if (auto* q = Forms::Get().messengerQuest; q && q->GetCurrentStageID() < 20) {
								Papyrus::CallMethod(q, "Quest", "SetStage", 20);
							}
							msg->EvaluatePackage(true, false);
						}
					}
				}
			}

			const bool outOfSightDone = !inView && (dist > 1100.0f || messengerElapsed_ >= 35.0f);
			if (outOfSightDone || messengerElapsed_ >= kMessengerLeaveTimeout) {
				logger::info("Despawning departing courier (dist={:.0f}, elapsed={:.0f}s, inView={})",
					dist, messengerElapsed_, inView);
				CleanupMessenger();
			}
			return;
		}

		// kApproaching
		{
			auto* ui = RE::UI::GetSingleton();
			const bool inDialogue = ui && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
			const bool inCombat = a_player && a_player->IsInCombat();
			if (!messengerEverLoaded_ || (!inCombat && !inDialogue)) {
				messengerElapsed_ += a_dt;
			}
		}
		auto it = std::ranges::find_if(debts_, [sp = messengerSpouse_](const DivorceDebt& d) { return d.spouse == sp; });
		if (it == debts_.end() || !Config().divorcePenalties) {
			// Debt was paid/cleared early or penalties turned off while approaching.
			if (!msg || !loaded || playerIndoors || (!inView && dist > 1100.0f)) {
				CleanupMessenger();
			} else {
				StartCourierLeaving();
			}
			return;
		}

		// If the courier never even loaded 3D, that's a failed load — NOT a player evasion.
		if (!messengerEverLoaded_) {
			if (!msg || messengerElapsed_ >= kMessengerLoadGrace || playerIndoors) {
				logger::info("Courier [{:08X}] failed to load 3D (elapsed={:.1f}s, indoors={}); not counting as evasion, retrying in {:.0f}s",
					messengerRef_, messengerElapsed_, playerIndoors, kMessengerLoadRetryCooldown);
				it->state = DivorceDebt::State::kPendingCourier;
				messengerCooldown_ = kMessengerLoadRetryCooldown;
				CleanupMessenger();
			}
			return;
		}

		// Courier loaded 3D and was actively pursuing: check for real evasion.
		if (!msg || !loaded) {
			RecordCourierEvasion(*it, "courier unloaded during pursuit");
			return;
		}
		if (msg->IsDead()) {
			RecordCourierEvasion(*it, "courier killed");
			return;
		}
		if (playerIndoors) {
			RecordCourierEvasion(*it, "player entered interior");
			return;
		}
		if (dist > 3500.0f) {
			RecordCourierEvasion(*it, "player fled out of range");
			return;
		}

		messengerReevalAccum_ += a_dt;
		if (messengerReevalAccum_ >= 15.0f) {
			messengerReevalAccum_ = 0.0f;
			msg->EvaluatePackage(true, false);
		}

		if (messengerElapsed_ >= kMessengerApproachTimeout) {
			RecordCourierEvasion(*it, "approach timeout");
		}
	}

	void Divorce::OnGameLoaded()
	{
		std::scoped_lock l(lock_);
		popupOpen_ = false;
		popupConfirmed_ = false;
		popupRetryCount_ = 0;
		++popupGen_;
		popupAbortedSpouses_.clear();
		sffBlockedPrev_.clear();
		sffRemindTicks_ = 0;
		messengerCooldown_ = 0.0f;
		CleanupMessenger();
		MigrateLegacyCourierChest();
		const float now = GameDaysPassed();
		auto& f = Forms::Get();
		for (auto& d : debts_) {
			if (d.state == DivorceDebt::State::kCourierSent) {
				// Interrupted mid-approach before delivery: queue a fresh courier attempt.
				d.state = DivorceDebt::State::kPendingCourier;
				d.triggerDay = std::min(d.triggerDay, now);
				d.deadlineDay = 0.0f;
			}
			// Note: kAwaitingChoice stays kAwaitingChoice; Update() will re-open the popup once
			// without spawning a second courier or giving a second notice.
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

	void Divorce::OnDivorced(RE::Actor* a_actor, const std::string& a_name, std::int32_t a_arrangementGold)
	{
		bool created = false;
		{
			std::scoped_lock l(lock_);
			if (!Config().divorcePenalties || !a_actor) return;

			auto& f = Forms::Get();
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player || !f.gold) return;

			const auto id = a_actor->GetFormID();
			const std::int32_t baseGold = (a_arrangementGold >= 0) ? a_arrangementGold : ItemCount(player, f.gold);
			const std::int32_t debtAmount = std::max<std::int32_t>(baseGold / 2, kMinDebtGold);
			const float now = GameDaysPassed();

			// Replace any existing debt for the same ex-spouse cleanly.
			std::erase_if(debts_, [id](const DivorceDebt& d) { return d.spouse == id; });
			popupAbortedSpouses_.erase(id);

			DivorceDebt d;
			d.spouse = id;
			d.name = a_name;
			d.state = DivorceDebt::State::kPendingCourier;
			d.amount = debtAmount;
			d.triggerDay = now + kCourierDelayDays;
			d.evasionCount = 0;
			debts_.push_back(std::move(d));
			SyncGlobal();
			created = true;

			logger::info("Divorce penalty queued for {} [{:08X}]: {} gold (source={}, baseGold={}, courier after day {:.2f})",
				a_name, id, debtAmount, a_arrangementGold >= 0 ? "locked-at-arrangement" : "current-gold-fallback",
				baseGold, now + kCourierDelayDays);
			Notify(fmt::format("A courier will deliver an annulment notice for {} ({} gold).", a_name, debtAmount));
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
			popupAbortedSpouses_.erase(a_ref);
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
			popupAbortedSpouses_.clear();
			messengerCooldown_ = 0.0f;
			pausedAtDay_ = -1.0f;
			sffRemindTicks_ = 0;
			popupOpen_ = false;
			popupConfirmed_ = false;
			popupRetryCount_ = 0;
			++popupGen_;
			CleanupMessenger();
			SyncGlobal();
			logger::info("Cleared all divorce annulment debts and ex-spouse blocks");
		}
		Courtship::Get().RefreshGlobals();
	}

	void Divorce::ShowAnnulmentPopup(RE::FormID a_spouse)
	{
		std::scoped_lock l(lock_);
		if (popupOpen_ || !Config().divorcePenalties) return;

		auto it = std::ranges::find_if(debts_, [a_spouse](const DivorceDebt& d) {
			return d.spouse == a_spouse && d.state == DivorceDebt::State::kAwaitingChoice;
		});
		if (it == debts_.end()) return;
		if (popupAbortedSpouses_.contains(a_spouse)) return;

		auto* ui = RE::UI::GetSingleton();
		if (!ui || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
			Later(150ms, [a_spouse]() { Divorce::Get().ShowAnnulmentPopup(a_spouse); });
			return;
		}

		const std::int32_t refusedAmt = RefusalAmount(it->amount);
		const std::string body = fmt::format(
			"Notice of Marital Annulment\n\n"
			"Settlement owed to {}: {} gold.\n\n"
			"Refusing is final: {} will never remarry or follow you again, hired thugs will hunt you in the wilderness, "
			"and calling them off later costs {} gold (+50%).",
			it->name, it->amount, it->name, refusedAmt);

		const std::vector<std::string> buttons = {
			fmt::format("Pay ({} gold)", it->amount),
			"Refuse to pay",
		};

		const auto gen = ++popupGen_;
		popupOpen_ = true;
		popupConfirmed_ = false;

		logger::info("Popup requested for {} ({} gold, attempt {}/{})",
			it->name, it->amount, popupRetryCount_ + 1, kPopupMaxAttempts);

		if (!ShowChoiceBox(body, buttons, [a_spouse](std::uint8_t idx) {
				Divorce::Get().HandlePopupChoice(a_spouse, idx);
			}, -1)) {
			popupOpen_ = false;
			++popupRetryCount_;
			logger::error("ShowChoiceBox failed to queue for {} (attempt {}/{})", it->name, popupRetryCount_, kPopupMaxAttempts);
			if (popupRetryCount_ >= kPopupMaxAttempts) {
				popupRetryCount_ = 0;
				popupAbortedSpouses_.insert(a_spouse);
				Notify("Could not open the annulment popup. Please settle your debt in the F8 mod window.");
				StartCourierLeaving();
			} else {
				Later(500ms, [a_spouse]() { Divorce::Get().ShowAnnulmentPopup(a_spouse); });
			}
			return;
		}

		// Watchdog: verify MessageBoxMenu actually opened after a short grace delay.
		Later(500ms, [gen, a_spouse]() {
			Divorce::Get().VerifyAnnulmentPopupOpen(gen, a_spouse);
		});
	}

	void Divorce::VerifyAnnulmentPopupOpen(std::uint64_t a_gen, RE::FormID a_spouse)
	{
		bool shouldRetry = false;
		{
			std::scoped_lock l(lock_);
			if (!popupOpen_ || popupGen_ != a_gen) return;

			auto* ui = RE::UI::GetSingleton();
			if (ui && ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME)) {
				popupConfirmed_ = true;
				popupRetryCount_ = 0;
				logger::info("Popup confirmed open for spouse [{:08X}]", a_spouse);
				return;
			}

			// MessageBoxMenu did not open! Clear flag and retry up to kPopupMaxAttempts.
			popupOpen_ = false;
			popupConfirmed_ = false;
			++popupRetryCount_;
			logger::error("Popup watchdog: MessageBoxMenu not open after 500ms for [{:08X}] (attempt {}/{})",
				a_spouse, popupRetryCount_, kPopupMaxAttempts);

			if (popupRetryCount_ >= kPopupMaxAttempts) {
				popupRetryCount_ = 0;
				popupAbortedSpouses_.insert(a_spouse);
				Notify("Could not open the annulment popup. Please settle your debt in the F8 mod window.");
				StartCourierLeaving();
				return;
			}
			shouldRetry = true;
		}
		if (shouldRetry) {
			Later(500ms, [a_spouse]() { Divorce::Get().ShowAnnulmentPopup(a_spouse); });
		}
	}

	void Divorce::HandlePopupChoice(RE::FormID a_spouse, std::uint8_t a_choice)
	{
		bool requeue = false;
		{
			std::scoped_lock l(lock_);
			popupOpen_ = false;
			popupConfirmed_ = false;
			popupRetryCount_ = 0;
			++popupGen_;

			auto it = std::ranges::find_if(debts_, [a_spouse](const DivorceDebt& d) {
				return d.spouse == a_spouse && d.state == DivorceDebt::State::kAwaitingChoice;
			});
			if (it == debts_.end()) return;

			if (a_choice == 0) {
				logger::info("Button pressed: index=0 (Pay) for {} ({} gold)", it->name, it->amount);
				auto& f = Forms::Get();
				auto* player = RE::PlayerCharacter::GetSingleton();
				const std::int32_t playerGold = (player && f.gold) ? ItemCount(player, f.gold) : 0;
				if (playerGold < it->amount) {
					const std::int32_t missing = it->amount - playerGold;
					it->state = DivorceDebt::State::kGracePeriod;
					it->deadlineDay = GameDaysPassed() + kMaramalGraceDays;
					SyncGlobal();
					logger::info("Insufficient gold for {} (have {}, need {}, missing {}); moved to 3-day Maramal grace period",
						it->name, playerGold, it->amount, missing);
					Notify(fmt::format("You need {} more gold ({} total) to settle your annulment with {}. You have 3 days to pay Maramal (or via the F8 menu).",
						missing, it->amount, it->name));
					StartCourierLeaving();
				} else {
					PayDebt(a_spouse, false);
					StartCourierLeaving();
				}
			} else if (a_choice == 1) {
				logger::info("Button pressed: index=1 (Refuse) for {} ({} gold)", it->name, it->amount);
				RefuseDebt(*it);
				StartCourierLeaving();
			} else {
				// Cancel key (Esc/Tab/B) or unexpected index: never treat as refusal; re-queue the choice.
				logger::info("Button pressed: index={} (cancel/unexpected) for {}; re-queuing popup", a_choice, it->name);
				requeue = true;
			}
		}
		if (requeue) {
			Later(100ms, [a_spouse]() { Divorce::Get().ShowAnnulmentPopup(a_spouse); });
		}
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
				const std::int32_t missing = it->amount - playerGold;
				Notify(fmt::format("You need {} more gold ({} total) to settle your annulment with {}.",
					missing, it->amount, it->name));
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
			if (prevState == DivorceDebt::State::kCourierSent) {
				RemoveNoticeFromCourierChest();
			}

			debts_.erase(it);
			popupAbortedSpouses_.erase(a_spouse);

			if (messengerSpouse_ == a_spouse && messengerPhase_ == MessengerPhase::kApproaching) {
				StartCourierLeaving();
			}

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
				detail = "courier on the way";
			} else if (d->state == DivorceDebt::State::kAwaitingChoice) {
				detail = "awaiting decision";
			} else if (d->state == DivorceDebt::State::kCourierAbandoned) {
				detail = "settle with Maramal";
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
		const auto gen = ++popupGen_;
		popupOpen_ = true;
		popupConfirmed_ = false;
		logger::info("Popup requested: Maramal settlement ({} payable debt(s))", affordableIds.size());
		if (!ShowChoiceBox(body, buttons, [choices = std::move(affordableIds)](std::uint8_t idx) {
				Divorce::Get().HandleMaramalChoice(choices, idx);
			}, cancelIdx)) {
			popupOpen_ = false;
			logger::error("ShowChoiceBox failed for Maramal settlement");
			Notify("Could not open the annulment menu. Please settle your debt in the F8 mod window.");
			return;
		}
		Later(500ms, [gen]() {
			Divorce::Get().VerifyMaramalPopupOpen(gen);
		});
	}

	void Divorce::VerifyMaramalPopupOpen(std::uint64_t a_gen)
	{
		std::scoped_lock l(lock_);
		if (!popupOpen_ || popupGen_ != a_gen) return;
		auto* ui = RE::UI::GetSingleton();
		if (ui && ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME)) {
			popupConfirmed_ = true;
			logger::info("Popup confirmed open: Maramal settlement");
			return;
		}
		popupOpen_ = false;
		popupConfirmed_ = false;
		logger::error("Popup watchdog: Maramal settlement MessageBoxMenu not open after 500ms");
		Notify("Could not open the annulment popup. Please settle your debt in the F8 mod window.");
	}

	void Divorce::HandleMaramalChoice(std::vector<RE::FormID> a_choices, std::uint8_t a_idx)
	{
		{
			std::scoped_lock l(lock_);
			popupOpen_ = false;
			popupConfirmed_ = false;
			++popupGen_;
		}
		logger::info("Button pressed: Maramal settlement index={} (choices={})", a_idx, a_choices.size());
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
			popupAbortedSpouses_.erase(id);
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
				popupAbortedSpouses_.erase(it->spouse);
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
				if (d.evasionCount >= kMessengerMaxAttempts) {
					d.state = DivorceDebt::State::kCourierAbandoned;
				} else if (now >= d.triggerDay && messengerPhase_ == MessengerPhase::kIdle &&
				           messengerCooldown_ <= 0.0f && !popupOpen_ && IsSettlementOutdoorsSafe(player)) {
					const auto res = SpawnMessenger(d);
					if (res == SpawnResult::kDeferred) {
						messengerCooldown_ = kMessengerDeferCooldown;
					} else if (res == SpawnResult::kFailed) {
						messengerCooldown_ = kMessengerRetryCooldown;
					}
				}
				break;
			case DivorceDebt::State::kCourierSent:
				// No active courier approaching: hand back to pending queue (does not inspect inventory).
				if (messengerPhase_ == MessengerPhase::kIdle) {
					d.state = DivorceDebt::State::kPendingCourier;
				}
				break;
			case DivorceDebt::State::kAwaitingChoice:
				// Persisted delivered-waiting-for-choice state (e.g. after save/load):
				// re-open popup once when player is not busy, without spawning a courier or giving another notice.
				if (!popupOpen_ && !popupAbortedSpouses_.contains(d.spouse) && !PlayerBusy()) {
					ShowAnnulmentPopup(d.spouse);
				}
				break;
			case DivorceDebt::State::kCourierAbandoned:
				// Permanently stopped courier: marriage block only, no thugs, no deadline; settle via Maramal or F8.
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
			a_intfc->WriteRecordData(d.evasionCount);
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
		if (a_version != 1 && a_version != 2 && a_version != 3 && a_version != 4) return;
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
			if (a_version >= 4) {
				a_intfc->ReadRecordData(d.evasionCount);
			}
			if (const auto id = resolve(raw)) {
				d.spouse = id;
				const std::int32_t maxSt = a_version >= 4 ? 6 : (a_version >= 2 ? 4 : 3);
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
		popupAbortedSpouses_.clear();
		pausedAtDay_ = -1.0f;
		sffRemindTicks_ = 0;
		popupOpen_ = false;
		popupConfirmed_ = false;
		popupRetryCount_ = 0;
		++popupGen_;
		messengerPhase_ = MessengerPhase::kIdle;
		messengerRef_ = 0;
		leaveMarkerRef_ = 0;
		messengerSpouse_ = 0;
		messengerSpawnPos_ = {};
		messengerEverLoaded_ = false;
		messengerSnappedOnLoad_ = false;
		messengerTalkedToPlayer_ = false;
		messengerGreeted_ = false;
		messengerElapsed_ = 0.0f;
		messengerCooldown_ = 0.0f;
		messengerReevalAccum_ = 0.0f;
		messengerLeaveApplied_ = false;
		messengerLeaveRetryAccum_ = 0.0f;
		messengerLeaveLastPos_ = {};
		messengerLeaveHasPos_ = false;
	}
}
