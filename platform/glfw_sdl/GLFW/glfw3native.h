// The SDL2-backed GLFW shim has no native-handle access. The only caller
// (live-resize hook in main.cpp) is Windows-only and is compiled out elsewhere.
#pragma once
#include "glfw3.h"
