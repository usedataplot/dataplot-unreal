#!/bin/sh
# Tests the core, in the way the engine compiles it: without exceptions, and strict about shadowing.
set -e
cd "$(dirname "$0")"
rm -rf build && mkdir build
core=../Source/DataPlot/Private/Core
strict="-std=c++17 -Wall -Wextra -Wshadow -Wconversion -Werror"
for file in Value Policy Sender Client; do
  ${CXX:-c++} $strict -fno-exceptions -fno-rtti -fsanitize=address,undefined -g -c "$core/$file.cpp" -o "build/$file.o" &
done
${CXX:-c++} $strict -fsanitize=address,undefined -g -c CoreTests.cpp -o build/CoreTests.o &
wait
${CXX:-c++} -fsanitize=address,undefined build/*.o -o build/tests
./build/tests
