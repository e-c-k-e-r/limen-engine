#pragma once

#include <limen/engine/ext.h>
#include <limen/ext/ext.h>

#include <limen/utils/window/window.h>
#include <limen/utils/serialize/serializer.h>
#include <limen/utils/thread/thread.h>
#include <memory>

namespace client {
	extern bool ready;
	extern bool terminated;
	// time control (headless console: pause/resume/step) lives engine-side as limen::paused / limen::stepBudget
	extern std::unique_ptr<limen::Window> window;
	extern limen::Serializer config;

	void initialize();
	void tick();
	void render();
	void terminate();
}