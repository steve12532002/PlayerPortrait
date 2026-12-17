#include "MenuUI.h"
#include "PortraitRenderer.h"
#include "Settings.h"

namespace
{
	void SetupLog()
	{
		auto path = logger::log_directory();
		if (!path) {
			return;
		}
		*path /= "PlayerPortrait.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("global", std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);
		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%H:%M:%S.%e] [%l] %v");
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		// kPostLoad：所有 SKSE 插件都已載入。SKSE 依檔名字母順序載入，PlayerPortrait 會比
		// SKSEMenuFramework 早載入，而框架標頭會快取第一次取得的函式指標，所以必須等到此時才註冊。
		if (a_msg->type == SKSE::MessagingInterface::kPostLoad) {
			MenuUI::Register();
		}
		// kDataLoaded 時渲染器與 swapchain 都已建立
		if (a_msg->type == SKSE::MessagingInterface::kDataLoaded) {
			if (PortraitRenderer::GetSingleton()->Install()) {
				logger::info("PlayerPortrait ready");
			} else {
				logger::error("PlayerPortrait failed to initialise; portrait disabled");
			}
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	SetupLog();

	Settings::GetSingleton()->Load();

	SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
	return true;
}
