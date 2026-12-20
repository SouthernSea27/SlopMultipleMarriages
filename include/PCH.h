#pragma once

// CommonLib must come before anything that pulls in <Windows.h>.
#include "RE/Skyrim.h"
#include "SKSE/SKSE.h"

#include <spdlog/sinks/basic_file_sink.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <variant>
#include <array>

namespace logger = SKSE::log;
using namespace std::literals;

namespace RE
{
	// Not declared in this CommonLibSSE-NG revision; layout matches the engine event.
	struct TESTopicInfoEvent
	{
		enum class TopicInfoEventType : std::uint32_t
		{
			kTopicBegin = 0,
			kTopicEnd = 1
		};

		NiPointer<TESObjectREFR> speakerRef;       // 00
		void*                    unk08;            // 08
		FormID                   topicInfoFormID;  // 10
		TopicInfoEventType       type;             // 14
		std::uint16_t            unk18;            // 18
	};
}
