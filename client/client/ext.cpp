#include "../main.h"
#include "headless.h"

#include <limen/utils/io/inputs.h>
#include <limen/utils/window/window.h>
#include <limen/utils/image/image.h>
#include <limen/utils/audio/audio.h>
#include <limen/spec/terminal/terminal.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/renderer/renderer.h>
#include <limen/utils/window/payloads.h>
#include <limen/utils/io/console.h>
#include <limen/engine/settings/settings.h>
#include <limen/utils/debug/profile.h>

#include <limen/ext/openvr/openvr.h> // yuck
#if LIMEN_USE_LUA
#include <limen/ext/lua/lua.h>
#endif

bool client::ready = false;
bool client::terminated = false;
std::unique_ptr<limen::Window> client::window;
limen::Serializer client::config;

namespace {
	limen::stl::string windowMode = "windowed"; // what window.mode the window is in, which a change leaves
}

void client::initialize() {
	limen::load();

	client::config = limen::config;

	/* Initialize window */ {
		// Window size
		pod::Vector2i size = limen::vector::decode( client::config["window"]["size"], pod::Vector2i{} );
		if ( size.x <= 0 && size.y <= 0 ) {
			if ( client::headless::active() ) {
				// no display to query; fall back to a fixed size
				size = client::headless::defaultSize;
			} else {
				// request system size
				auto resolution = limen::Window::getResolution();
				client::config["window"]["size"][0] = (size.x = resolution.x);
				client::config["window"]["size"][1] = (size.y = resolution.y);
			}
		}
		client::headless::configure();
		// Window title
		limen::stl::string title; {
			title = client::config["window"]["title"].as<std::string>();
		}
		if ( !client::headless::active() ) {
			// Terminal window;
			spec::terminal.setVisible( client::config["window"]["terminal"]["visible"].as<bool>() );
		}
		// Window's context settings
		limen::renderer::settings::width = size.x;
		limen::renderer::settings::height = size.y;
		// backend chosen at runtime (null window when limen::headless)
		client::window.reset( limen::Window::create_instance( size, title ) );
		limen::renderer::window = client::window.get();
	#if !LIMEN_ENV_DREAMCAST
		if ( !client::headless::active() ) {
			// Set refresh rate
			limen::config["window"]["refresh rate"] = client::window->getRefreshRate();
			// Miscellaneous
			client::window->setVisible(client::config["window"]["visible"].as<bool>());
			client::window->setCursorVisible(client::config["window"]["mouse"]["visible"].as<bool>());
			client::window->setKeyRepeatEnabled(client::config["window"]["keyboard"]["repeat"].as<bool>());
		//	client::window->centerWindow();
		//	client::window->setPosition({0, 0});
		//	client::window->setMouseGrabbed(true);

			if ( client::config["window"]["icon"].is<std::string>() ) {
				pod::Image icon;
				limen::image::open( icon, client::config["window"]["icon"].as<std::string>() );
				client::window->setIcon({(int) icon.size.x, (int) icon.size.y}, ((uint8_t*)icon.pixels.data()));
			}

			client::window->setTitle(title);
		}
	#endif
	}
	
	/* Initialize hooks */ {
		limen::hook::add( "window:Mouse.CursorVisibility", [&]( pod::payloads::windowMouseCursorVisibility& payload ){
			client::window->setCursorVisible(payload.mouse.visible);
			client::window->setMouseGrabbed(!payload.mouse.visible);
			client::config["mouse"]["visible"] = payload.mouse.visible;
			client::config["window"]["mouse"]["center"] = !payload.mouse.visible;
		});
		limen::hook::add( "window:Mouse.Lock", [&](){
			if ( client::window->hasFocus() ) {
				client::window->setMousePosition({
					client::window->getSize().x * 0.5f,
					client::window->getSize().y * 0.5f,
				});
			}
		});
		limen::hook::add( "window:Closed", [&]( pod::payloads::windowEvent& json ){
			client::ready = false;
		} );
		limen::hook::add( "window:Title.Changed", [&]( pod::payloads::windowTitleChanged& payload ){
			if ( payload.invoker != "os" ) client::window->setTitle( payload.window.title );
		} );
		limen::hook::add( "window:Resized", [&]( pod::payloads::windowResized& payload ){
			if ( payload.window.size.x == 0 || payload.window.size.y == 0 ) return; // (nothing to draw into: a render target of none fails)
			if ( payload.window.size.x == limen::renderer::settings::width && payload.window.size.y == limen::renderer::settings::height ) return;
			
			if ( payload.invoker != "os" ) client::window->setSize(payload.window.size);
			// Update viewport
		#if LIMEN_USE_OPENVR
			if ( ext::openvr::enabled ) return;
		#endif

			// (a backend drawn at a size of its own does not follow the window)
			if ( !ext::json::isArray( limen::settings::get( limen::stl::string( "engine.ext." ) + limen::renderer::backend->name + ".framebuffer.size" ) ) ) {
				limen::renderer::settings::width = payload.window.size.x;
				limen::renderer::settings::height = payload.window.size.y;
			}
			limen::renderer::states::resized = true;
		} );
	}
	// the window's settings (limen::settings): its size is the picture's, which each render mode draws its own scale of
	{
		ext::json::Value modes; ext::json::decode( modes, limen::stl::string( R"(["windowed","borderless","fullscreen"])" ) );
		limen::settings::declare( { "window.size", "the window's size in pixels ([w, h])" }, []( limen::settings::Changed& changed ){
			pod::payloads::windowResized event;
			event.type = "window:Resized"; event.invoker = "settings";
			event.window.size = limen::vector::decode( limen::settings::get( changed.name ), event.window.size );
			if ( event.window.size.x > 0 && event.window.size.y > 0 ) limen::hook::call( "window:Resized", event );
		});
		limen::settings::declare( { "window.mode", "a window, a borderless one the size of the screen, or the screen's", limen::settings::Apply::LIVE, modes }, []( limen::settings::Changed& changed ){
			if ( client::headless::active() ) return;
			const auto was = ::windowMode, now = limen::settings::get( changed.name ).as<limen::stl::string>( "windowed" );
			if ( was != "windowed" ) client::window->toggleFullscreen( was == "borderless" ); // (out of it)
			if ( now != "windowed" ) client::window->toggleFullscreen( now == "borderless" );
			::windowMode = now;
		});
	}
#if !LIMEN_ENV_DREAMCAST
	if ( !client::headless::active() ) {
		::windowMode = client::config["window"]["mode"].as<std::string>( "windowed" );
		if ( ::windowMode == "fullscreen" ) client::window->toggleFullscreen();
		else if ( ::windowMode == "borderless" ) client::window->toggleFullscreen( true );
	}
#endif

	// headless commands/queue/socket all live engine-side now (limen::console + limen::io::socket),
	// registered during limen::initialize -- nothing left to set up here

	client::ready = true;
#if LIMEN_ENV_DREAMCAST
	client::window->pollEvents();
#endif
}

void client::tick() {
	// drain the command channels on the main thread (headless stdin and/or --io-socket; headful keeps window input below)
	if ( client::headless::ioActive() ) client::headless::tick();
	if ( !client::headless::active() ) {
		client::window->bufferInputs();
		client::window->pollEvents();

		if ( client::window->hasFocus() ) {
			// fullscreener
			TIMER(1, (limen::inputs::kbm::states::LAlt || limen::inputs::kbm::states::RAlt) && limen::inputs::kbm::states::Enter ) {
				limen::renderer::states::resized = true;
				client::window->toggleFullscreen( false );
			}
			// mouse move
			limen::inputs::kbm::states::Mouse = {};
			if ( client::config["window"]["mouse"]["center"].as<bool>(false) ) {
				auto size = client::window->getSize();
				auto current = client::window->getMousePosition();
				pod::Vector2i center = {
					size.x * 0.5f,
					size.y * 0.5f,
				};
				client::window->setMousePosition( center );
				client::window->setCursorVisible(false);


			#if LIMEN_INPUT_USE_ENUM_MOUSE
				limen::inputs::kbm::states::Mouse = {
					(float) (current.x - center.x) / (float) size.x,
					(float) (current.y - center.y) / (float) size.y,
				};
			#else
				limen::hook::call("window:Mouse.Moved", pod::payloads::windowMouseMoved{
					{
						{ "window:Mouse.Moved", "client", },
						{ pod::Vector2ui{ size.x, size.y }, },
					},
					{ center, current - center, 0 }
				});
			#endif
			} else {
			#if LIMEN_INPUT_USE_ENUM_MOUSE
			//	limen::inputs::kbm::states::Mouse = { 0, 0 };
			#endif
			}
		}
	}
}

void client::render() {
	LIMEN_PROFILE_ZONE("present"); // (the window's buffers swapped: GLdc sends the frame to the PVR here)
	client::window->display();
}

void client::terminate() {
	client::headless::terminate();
	client::window->terminate();
}