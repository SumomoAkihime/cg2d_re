#pragma once

// The full 81×81 tactical terrain can submit both a floor tile and an object per
// cell. Leave room for actors and UI even when the entire area fits on screen.
#define MAX_QUEUE_SIZE 16384
static_assert(MAX_QUEUE_SIZE <= 32767, "Graphic queue counts and indices use signed 16-bit values.");
