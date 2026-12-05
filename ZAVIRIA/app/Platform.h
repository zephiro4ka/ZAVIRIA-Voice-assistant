#pragma once
// Единая точка подключения ОС: в Windows — windows.h без макросов min/max, в Linux — заменители MSVC.

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include "../platform/Compat.h"
#endif
#include "../platform/Os.h"
