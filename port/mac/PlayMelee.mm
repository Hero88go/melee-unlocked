// Apple Silicon launcher and host diagnostics. SPDX-License-Identifier: GPL-2.0-or-later
#import <Metal/Metal.h>
#import <AppKit/AppKit.h>
#include "host_services.h"
#include "orca_bridge.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <filesystem>
#include <stdexcept>

#ifndef __arm64__
#error Build this target for Apple Silicon
#endif

static void check_metal() {
  id<MTLDevice> gpu = MTLCreateSystemDefaultDevice();
  if (!gpu) throw std::runtime_error("No Metal device available");
  auto* descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                       width:4 height:4 mipmapped:NO];
  descriptor.storageMode = MTLStorageModeShared;
  descriptor.usage = MTLTextureUsageRenderTarget;
  id<MTLTexture> target = [gpu newTextureWithDescriptor:descriptor];
  id<MTLCommandQueue> queue = [gpu newCommandQueue];
  id<MTLCommandBuffer> command = [queue commandBuffer];
  auto* pass = [MTLRenderPassDescriptor renderPassDescriptor];
  auto* color = pass.colorAttachments[0];
  color.texture = target;
  color.loadAction = MTLLoadActionClear;
  color.storeAction = MTLStoreActionStore;
  color.clearColor = MTLClearColorMake(0, 1, 0, 1);
  if (!target || !command) throw std::runtime_error("Metal resource allocation failed");
  id<MTLRenderCommandEncoder> encoder = [command renderCommandEncoderWithDescriptor:pass];
  if (!encoder) throw std::runtime_error("Metal render encoder unavailable");
  [encoder endEncoding];
  [command commit];
  [command waitUntilCompleted];
  if (command.status != MTLCommandBufferStatusCompleted) throw std::runtime_error("Metal render failed");
  uint8_t pixels[16][4]{};
  [target getBytes:pixels bytesPerRow:16 fromRegion:MTLRegionMake2D(0,0,4,4) mipmapLevel:0];
  for (auto& p : pixels)
    if (p[0] || p[1]!=255 || p[2] || p[3]!=255) throw std::runtime_error("Metal pixel mismatch");
  std::printf("Metal clear and readback passed on %s\n", gpu.name.UTF8String);
}

int main(int argc, char** argv) {
  @autoreleasepool {
    const bool finder = argc == 1 || (argc == 2 && std::string(argv[1]).find("-psn_") == 0);
    try {
      std::string path;
      char playFlag[] = "--play";
      char* launch[] = {argv[0], playFlag, nullptr, nullptr};
      if (finder) {
        NSString* iso = [NSHomeDirectory() stringByAppendingPathComponent:@"Documents/GC ISO/GALE01.iso"];
        if (![[NSFileManager defaultManager] isReadableFileAtPath:iso] ||
            ([NSEvent modifierFlags] & NSEventModifierFlagOption)) {
          [NSApplication sharedApplication];
          [NSApp activateIgnoringOtherApps:YES];
          NSOpenPanel* picker = [NSOpenPanel openPanel];
          picker.message = @"Choose your Melee NTSC 1.02 ISO";
          picker.prompt = @"Play";
          if ([picker runModal] != NSModalResponseOK) return 0;
          iso = picker.URL.path;
        }
        path = iso.fileSystemRepresentation;
        launch[2] = path.data();
        argv = launch;
        argc = 3;
      }
      std::string error;
      if (argc == 2 && std::string(argv[1]) == "--diagnostics") {
        std::puts("Melee Unlocked | macOS arm64 host diagnostics");
        if (!linux_host::service_self_test(std::filesystem::temp_directory_path().c_str(), &error))
          throw std::runtime_error(error);
        if (linux_host::memory_pointer(0, 1)) throw std::runtime_error("MEM1 still active after shutdown");
        check_metal();
        return 0;
      }
      if (argc == 2 && std::string(argv[1]) == "--check-adapter") {
        orca::Adapter adapter;
        if (!adapter.open()) throw std::runtime_error("No GameCube adapter connected");
        return orca::test(adapter);
      }
      const std::string mode = argv[1];
      const bool play = mode == "--play";
      if (!(play && argc >= 3) && !(mode == "--check-iso" && argc == 3)) {
        std::fprintf(stderr, "Usage: %s [--check-iso path | --play path [host options...]]\n", argv[0]);
        return mode == "--help" ? 0 : 2;
      }
      for (int i = 3; i < argc; ++i)
        if (std::string(argv[i]) == "--iso") throw std::runtime_error("Supply the disc only once");
      if (!linux_host::check_disc(argv[2], &error)) throw std::runtime_error(error);
      std::puts("ARM64 disc validation passed");
      if (!play) return 0;

      // The Intel host and its ELF game must stay in the same process.
      const char* app = std::getenv("MELEE_MAC_APP");
      const auto contents = std::filesystem::path(app && *app ? app : "/Applications/MeleeUnlocked.app") / "Contents";
      const auto exe = contents / "MacOS/MeleeUnlocked";
      if (access(exe.c_str(), X_OK) || !std::filesystem::is_regular_file(contents / "Resources/melee_game.so"))
        throw std::runtime_error("Missing Mac host or game library. Set MELEE_MAC_APP to a complete MeleeUnlocked.app");
      std::vector<std::string> args{exe.string(), "--iso", argv[2]};
      args.insert(args.end(), argv + 3, argv + argc);
      std::vector<char*> command;
      for (auto& arg : args) command.push_back(arg.data());
      command.push_back(nullptr);
      if (setenv("ROSETTA_ADVERTISE_AVX", "1", 1)) throw std::runtime_error("Cannot configure Rosetta");
      std::printf("Starting Rosetta compatibility mode with %s\n", exe.c_str());
      std::fflush(stdout);
      if (!getenv("MELEE_NO_GC_ADAPTER") && !getenv("YOUGAME_STDIO") &&
          !(finder && ([NSEvent modifierFlags] & NSEventModifierFlagShift))) {
        orca::Adapter adapter;
        if (adapter.open()) return orca::launch(adapter, command.data());
      }
      execv(exe.c_str(), command.data());
      throw std::runtime_error(std::string("Cannot start Mac host (requires Rosetta): ") + std::strerror(errno));
    } catch (const std::exception& e) {
      if (finder) {
        [NSApplication sharedApplication];
        [NSApp activateIgnoringOtherApps:YES];
        NSAlert* alert = [NSAlert new];
        alert.messageText = @"Could not start Melee";
        alert.informativeText = [NSString stringWithUTF8String:e.what()];
        [alert runModal];
      }
      std::fprintf(stderr, "%s\n", e.what());
      return 1;
    }
  }
}
