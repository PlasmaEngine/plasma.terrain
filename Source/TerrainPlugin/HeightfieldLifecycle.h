#pragma once

#include <Foundation/Basics.h>
#include <Foundation/Containers/HybridArray.h>

/// The owner holds its mutex across each operation. A removal triggered during
/// retirement belongs to the next frame and cannot invalidate the active loop.
class plHeightfieldRetirements
{
public:
  void Queue(plUInt32& inout_uiIndex)
  {
    if (inout_uiIndex != plInvalidIndex)
    {
      m_Indices.PushBack(inout_uiIndex);
      inout_uiIndex = plInvalidIndex;
    }
  }

  template <typename Release>
  void Drain(Release release)
  {
    if (m_Indices.IsEmpty())
      return;
    plHybridArray<plUInt32, 16> retired;
    retired.Swap(m_Indices);
    for (plUInt32 idx : retired)
      release(idx);
  }

private:
  plHybridArray<plUInt32, 16> m_Indices;
};

/// Physics needs a multiple of four samples. Only cells + 1 samples on each
/// axis belong to the visible tile. Padding and carved samples are holes.
struct plHeightfieldCollisionGrid
{
  constexpr explicit plHeightfieldCollisionGrid(plUInt32 uiCells)
    : m_uiCells(uiCells)
    , m_uiSide((uiCells + 4u) & ~3u)
  {
  }

  constexpr plUInt32 SourceIndex(plUInt32 x, plUInt32 y, bool bMirrorX, bool bMirrorY) const
  {
    if (bMirrorX)
      x = m_uiSide - 1 - x;
    if (bMirrorY)
      y = m_uiSide - 1 - y;
    return y * m_uiSide + x;
  }

  constexpr bool IsHole(plUInt32 index, plUInt8 uiMaterial) const
  {
    return index % m_uiSide > m_uiCells || index / m_uiSide > m_uiCells || uiMaterial == 0xFFu;
  }

  constexpr bool HasCompleteReadback(plUInt64 uiHeightBytes, plUInt64 uiMaskBytes) const
  {
    const plUInt64 side = m_uiCells + 9ull; // four extra rings on both sides
    return uiHeightBytes >= side * side * sizeof(float) && uiMaskBytes >= side * side * sizeof(plUInt64);
  }

  plUInt32 m_uiCells;
  plUInt32 m_uiSide;
};
