#include "Compat.h"
#include "Config.h"
#include "Courtship.h"
#include "Divorce.h"
#include "Events.h"
#include "Forms.h"
#include "Spouses.h"
#include "UI.h"

namespace
{
	constexpr std::uint32_t kSerializationID = 'MMAR';
	constexpr std::uint32_t kSpousesRecord = 'SPOU';
	constexpr std::uint32_t kSpousesVersion = 3;
	constexpr std::uint32_t kCourtshipRecord = 'CRTS';
	constexpr std::uint32_t kCourtshipVersion = 7;
	constexpr std::uint32_t kDivorceRecord = 'DIVR';
	constexpr std::uint32_t kDivorceVersion = 3;

	std::atomic<bool> g_inGame{ false };
	std::atomic<bool> g_tickInFlight{ false };
	std::chrono::steady_clock::time_point g_lastTickTime{};
	bool g_hasLastTick{ false };
	constexpr float kMaxTickDt = 2.0f;

	void InitLog()
	{
		auto dir = SKSE::log::log_directory();
		if (!dir) return;
		auto path = *dir / "SlopMultipleMarriages.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
		auto log = std::make_shared<spdlog::logger>("SlopMultipleMarriages", std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);
		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%H:%M:%S] [%l] %v");
	}

	void StartTicker()
	{
		static std::once_flag once;
		std::call_once(once, []() {
			std::thread([]() {
				while (true) {
					std::this_thread::sleep_for(1s);
					if (g_inGame && !g_tickInFlight.exchange(true, std::memory_order_acq_rel)) {
						SKSE::GetTaskInterface()->AddTask([]() {
							struct FlightGuard
							{
								~FlightGuard() { g_tickInFlight.store(false, std::memory_order_release); }
							} guard;
							if (!g_inGame) return;

							const auto now = std::chrono::steady_clock::now();
							float dt = 1.0f;
							if (g_hasLastTick) {
								dt = std::chrono::duration<float>(now - g_lastTickTime).count();
							}
							g_lastTickTime = now;
							g_hasLastTick = true;

							if (auto* ui = RE::UI::GetSingleton(); ui && ui->GameIsPaused()) {
								dt = 0.0f;
							} else {
								dt = std::clamp(dt, 0.0f, kMaxTickDt);
							}

							MM::Spouses::Get().Update();
							MM::Courtship::Get().Update(dt);
							MM::Divorce::Get().Update(dt);
						});
					}
				}
			}).detach();
		});
	}

	void OnGameReady()
	{
		auto& f = MM::Forms::Get();
		if (f.courtQuest && !f.courtQuest->IsEnabled()) f.courtQuest->Start();
		MM::Spouses::Get().ReapplyAll();
		MM::Courtship::Get().OnGameLoaded();
		MM::Divorce::Get().OnGameLoaded();
		g_lastTickTime = std::chrono::steady_clock::now();
		g_hasLastTick = true;
		MM::Util::SetInGame(true);
		g_inGame = true;

		if (f.pluginLoaded && !f.missingOwnForms.empty()) {
			const auto count = f.missingOwnForms.size();
			MM::Util::Later(2000ms, [count]() {
				const auto msg = fmt::format(
					"Slop Multiple Marriages: {} plugin record(s) failed to load. Open F8 -> Tools for details.",
					count);
				RE::DebugNotification(msg.c_str());
			});
		}
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			MM::Forms::Load();
			MM::Config().Load();
			MM::Courtship::Get().OnDataLoaded();
			MM::Events::Register();
			MM::Compat::Scan();
			MM::UI::Register();
			StartTicker();
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
			g_inGame = false;
			g_hasLastTick = false;
			MM::Util::SetInGame(false);
			MM::Util::BumpLoadGeneration();
			MM::UI::ClearCrosshairSnapshot();
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			OnGameReady();
			break;
		default:
			break;
		}
	}

	void OnSave(SKSE::SerializationInterface* a_intfc)
	{
		if (a_intfc->OpenRecord(kSpousesRecord, kSpousesVersion)) {
			MM::Spouses::Get().Save(a_intfc);
		}
		if (a_intfc->OpenRecord(kCourtshipRecord, kCourtshipVersion)) {
			MM::Courtship::Get().Save(a_intfc);
		}
		if (a_intfc->OpenRecord(kDivorceRecord, kDivorceVersion)) {
			MM::Divorce::Get().Save(a_intfc);
		}
	}

	void OnLoad(SKSE::SerializationInterface* a_intfc)
	{
		std::uint32_t type, version, length;
		while (a_intfc->GetNextRecordInfo(type, version, length)) {
			if (type == kSpousesRecord) MM::Spouses::Get().Load(a_intfc, version);
			else if (type == kCourtshipRecord) MM::Courtship::Get().Load(a_intfc, version);
			else if (type == kDivorceRecord) MM::Divorce::Get().Load(a_intfc, version);
		}
	}

	void OnRevert(SKSE::SerializationInterface*)
	{
		g_inGame = false;
		g_hasLastTick = false;
		MM::Util::SetInGame(false);
		MM::Util::BumpLoadGeneration();
		MM::Events::ResetClaims();
		MM::Spouses::Get().Revert();
		MM::Courtship::Get().Revert();
		MM::Divorce::Get().Revert();
		MM::UI::ClearCrosshairSnapshot();
	}
}

SKSEPluginInfo(
	.Version = { MM_VERSION_MAJOR, MM_VERSION_MINOR, MM_VERSION_PATCH, 0 },
	.Name = "SlopMultipleMarriages"sv,
	.Author = "Tester"sv,
	.StructCompatibility = SKSE::StructCompatibility::Independent,
	.RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary);

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	InitLog();
	SKSE::Init(a_skse);
	logger::info("Slop Multiple Marriages {} loading", MM_VERSION_STRING);

	SKSE::GetMessagingInterface()->RegisterListener(OnMessage);

	auto* ser = SKSE::GetSerializationInterface();
	ser->SetUniqueID(kSerializationID);
	ser->SetSaveCallback(OnSave);
	ser->SetLoadCallback(OnLoad);
	ser->SetRevertCallback(OnRevert);
	return true;
}
