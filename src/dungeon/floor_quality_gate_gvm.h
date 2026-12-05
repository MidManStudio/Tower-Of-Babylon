// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "floor_quality_gate_gvm.h and .c"
// ============================================================================
#ifndef FLOOR_QUALITY_GATE_GVM_H
#define FLOOR_QUALITY_GATE_GVM_H

#include <stddef.h>
#include <stdint.h>

// The compiled gindema-vm bytecode for MeetsTargets()/RouteMinFor(), ported
// bit-for-bit from this file's own dungeon_generator.c (see that file's
// GindemaMeetsTargets, TOWER_GINDEMA-gated). Generated from the gindema
// repository's crates/gindema-ffi/programs/floor_quality_gate.gvasm by
//   gindema-cli assemble programs/floor_quality_gate.gvasm floor_quality_gate.gvm
// Do not edit by hand: regenerate from the .gvasm (the one source of truth
// for the formula) and re-run the byte array through the same command
// whenever ROUTE_MIN, MAP_HEIGHT, WALKABLE_MIN_PCT or WALKABLE_MAX_PCT change
// in dungeon_generator.c, or the two will silently disagree.
extern const uint8_t g_floorQualityGateGvm[];
extern const size_t  g_floorQualityGateGvmLen;

#endif
