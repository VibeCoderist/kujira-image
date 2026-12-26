#pragma once

// The platform seam, split into four cohesive slices: shared device types,
// environment/system basics, OS shell actions, and media-device enumeration.
// Prefer the precise slice header where a consumer needs only one domain; this
// umbrella keeps the historical single-include seam working for the rest.
#include "platform/PlatformDevices.hpp"
#include "platform/PlatformShell.hpp"
#include "platform/PlatformSystem.hpp"
#include "platform/PlatformTypes.hpp"
