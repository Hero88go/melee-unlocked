# Sourced with sdk and out supplied by each isolated simulator test.
objects=()
for src in port/ios/App/MobileHost.cpp port/runtime/host/disc_fst_paths.cpp port/runtime/gx/gx_texture.cpp; do
    obj="$out/$(basename "$src").o"
    xcrun clang++ -target arm64-apple-ios16.0-simulator -isysroot "$sdk" -std=c++17 -DMU_IOS=1 -c "$src" -o "$obj"
    objects+=("$obj")
done
