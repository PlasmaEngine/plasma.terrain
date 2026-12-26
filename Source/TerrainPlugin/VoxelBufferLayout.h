#pragma once

#include <Foundation/Basics.h>
#include <Shaders/Terrain/Generation/VoxelMeshConstants.h>

/// One surface-nets volume. The renderer stores byte counts in 32 bits, including on 64-bit hosts.
/// The padded grid has a one-voxel border on each side, rounded to a multiple of eight.
struct plVoxelBufferLayout
{
  static_assert(sizeof(VoxelGpuVertex) == 64);
  static_assert(sizeof(VoxelMeshCounts) == 16);
  static constexpr plUInt64 MiB = 1024ull * 1024ull;
  static constexpr plInt32 DefaultBudgetMiB = 512; // 128³ needs just under 299 MiB, 256³ needs over 2 GiB.
  static constexpr plUInt32 DrawArgsBytes = 4 * sizeof(plUInt32);

  plUInt32 m_uiGridSide = 0;
  plUInt64 m_uiPackedBytes = 0;
  plUInt64 m_uiDistanceBytes = 0;
  plUInt64 m_uiVertexBytes = 0;
  plUInt64 m_uiIndexBytes = 0;

  static constexpr plVoxelBufferLayout Compute(plUInt32 uiResolution)
  {
    // The shared heightfield enum includes 512. Preserve its arithmetic for diagnostics,
    // but never round an unknown serialized value or issue a truncated request.
    if (uiResolution < 32 || uiResolution > 512 || (uiResolution & (uiResolution - 1)) != 0)
      return {};

    const plUInt64 grid = uiResolution + 8;
    const plUInt64 side = uiResolution + 1;
    const plUInt64 cells = side * side * side;
    return {static_cast<plUInt32>(grid), grid * grid * grid / 8 * sizeof(plUInt32),
      grid * grid * grid * sizeof(float), cells * sizeof(VoxelGpuVertex), cells * 18 * sizeof(plUInt32)};
  }

  constexpr plUInt64 GetTotalBytes() const
  {
    return m_uiPackedBytes + 2 * m_uiDistanceBytes + m_uiVertexBytes + m_uiIndexBytes + sizeof(VoxelMeshCounts) + DrawArgsBytes;
  }

  constexpr bool Fits(plUInt64 uiBudgetBytes) const
  {
    constexpr plUInt64 maxBufferBytes = 0xFFFFFFFFull;
    return m_uiGridSide != 0 && m_uiPackedBytes <= maxBufferBytes && m_uiDistanceBytes <= maxBufferBytes &&
           m_uiVertexBytes <= maxBufferBytes && m_uiIndexBytes <= maxBufferBytes && GetTotalBytes() <= uiBudgetBytes;
  }

  constexpr bool FitsReadback(plUInt64 uiVertexBytes, plUInt64 uiIndexBytes, plUInt32 uiTriangles) const
  {
    const plUInt64 bytes = static_cast<plUInt64>(uiTriangles) * 3 * sizeof(plUInt32);
    return m_uiGridSide != 0 && m_uiVertexBytes <= uiVertexBytes && bytes <= m_uiIndexBytes && bytes <= uiIndexBytes;
  }
};
