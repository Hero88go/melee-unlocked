mkdir -p build-ios/peer
objects=()
for file in port/third_party/enet/{callbacks,compress,host,list,packet,peer,protocol,unix,yg_enet_socket}.c; do
  obj="build-ios/peer/$(basename "$file").o"
  xcrun clang "${target[@]}" -DHAS_FCNTL=1 -DHAS_POLL=1 -DHAS_INET_PTON=1 \
    -DHAS_INET_NTOP=1 -DHAS_SOCKLEN_T=1 -c "$file" -o "$obj"
  objects+=("$obj")
done
xcrun clang++ "${target[@]}" -std=c++17 -O1 -fobjc-arc -DMU_IOS=1 -x objective-c++ \
  -Iport/runtime/host -Iport/runtime/hle -Iport/third_party -c port/runtime/hle/slippi_mm_service.cpp -o build-ios/peer/service.o
netflags=( -DMELEE_LINUX -DMELEE_SOURCE_PORT -DMELEE_PORT_VERSION='"1.0.98"' \
  -DYOUGAME_RANKED_BRANCH=1 -DMELEE_DOUBLES=1 -DMU_SQUAD=1 \
  -include port/linux/compat/windows.h -Iport/linux/compat -Iport/linux -Iport/app \
  -Iport/runtime/{ppc,hle,host,gx,mu_net,abi} -Iport/third_party -Inative \
  -Iport/third_party/imgui -Iport/third_party/monocypher)
