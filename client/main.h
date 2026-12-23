#pragma once

#include <limen/engine/ext.h>
#include <limen/ext/ext.h>

#include <limen/utils/window/window.h>
#include <limen/ext/json/json.h>
#include <limen/utils/thread/thread.h>
#include <memory>

namespace client {
	extern bool ready;
	extern bool terminated;
	// time control (headless console: pause/resume/step) lives engine-side as limen::paused / limen::stepBudget
	extern std::unique_ptr<limen::Window> window;
	extern ext::json::Value config;

	void initialize();
	void tick();
	void render();
	void terminate();
}