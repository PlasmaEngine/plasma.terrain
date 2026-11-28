#include <TerrainPlugin/TerrainPluginPCH.h>

#include <TerrainPlugin/Editing/TerrainPattern.h>

// clang-format off
PL_BEGIN_STATIC_REFLECTED_ENUM(plTerrainPatternShape, 1)
  PL_ENUM_CONSTANT(plTerrainPatternShape::Cells),
  PL_ENUM_CONSTANT(plTerrainPatternShape::Ridges),
  PL_ENUM_CONSTANT(plTerrainPatternShape::Rings),
  PL_ENUM_CONSTANT(plTerrainPatternShape::Dots),
  PL_ENUM_CONSTANT(plTerrainPatternShape::Terraces),
  PL_ENUM_CONSTANT(plTerrainPatternShape::Image),
PL_END_STATIC_REFLECTED_ENUM;
// clang-format on

namespace
{
  /// 0 to 1 from two integers, the same on every platform.
  float PatternHash(plUInt32 x, plUInt32 y)
  {
    plUInt32 h = x * 0x8da6b343u ^ y * 0xd8163841u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
  }

  float SmoothStep01(float t)
  {
    t = plMath::Clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
  }

  /// The built-in shapes on the unit square; every one repeats across its edges except Rings.
  float EvaluateShape(plTerrainPatternShape::Enum shape, float u, float v)
  {
    constexpr float fTwoPi = 2.0f * plMath::Pi<float>();
    switch (shape)
    {
      case plTerrainPatternShape::Ridges:
        return 0.5f + 0.5f * plMath::Cos(plAngle::MakeFromRadian(u * fTwoPi * 3.0f));

      case plTerrainPatternShape::Rings:
      {
        const float r = plVec2(u - 0.5f, v - 0.5f).GetLength();
        return 0.5f + 0.5f * plMath::Cos(plAngle::MakeFromRadian(r * fTwoPi * 4.0f));
      }

      case plTerrainPatternShape::Dots:
      {
        const float fu = u * 4.0f - plMath::Floor(u * 4.0f) - 0.5f;
        const float fv = v * 4.0f - plMath::Floor(v * 4.0f) - 0.5f;
        return SmoothStep01(1.0f - plVec2(fu, fv).GetLength() / 0.35f);
      }

      case plTerrainPatternShape::Terraces:
        return plMath::Floor(u * 5.0f) / 4.0f;

      default:
      {
        // stones: round bumps around points scattered in a 5 x 5 grid that wraps
        constexpr plInt32 iCells = 5;
        const float cx = u * iCells;
        const float cy = v * iCells;
        const plInt32 ix = static_cast<plInt32>(plMath::Floor(cx));
        const plInt32 iy = static_cast<plInt32>(plMath::Floor(cy));
        float fNearest = 10.0f;
        for (plInt32 j = -1; j <= 1; ++j)
        {
          for (plInt32 i = -1; i <= 1; ++i)
          {
            const plUInt32 wx = static_cast<plUInt32>(((ix + i) % iCells + iCells) % iCells);
            const plUInt32 wy = static_cast<plUInt32>(((iy + j) % iCells + iCells) % iCells);
            const plVec2 vPoint(ix + i + 0.2f + 0.6f * PatternHash(wx, wy), iy + j + 0.2f + 0.6f * PatternHash(wy + 17, wx + 5));
            fNearest = plMath::Min(fNearest, (plVec2(cx, cy) - vPoint).GetLength());
          }
        }
        return SmoothStep01(1.0f - fNearest / 0.75f);
      }
    }
  }
} // namespace

void plTerrainPattern::MakeBuiltIn(plTerrainPatternShape::Enum shape, plUInt32 uiSize)
{
  uiSize = plMath::Max(uiSize, 4u);
  m_uiWidth = uiSize;
  m_uiHeight = uiSize;
  m_Values.SetCountUninitialized(uiSize * uiSize);

  for (plUInt32 y = 0; y < uiSize; ++y)
  {
    for (plUInt32 x = 0; x < uiSize; ++x)
      m_Values[y * uiSize + x] = plMath::Clamp(EvaluateShape(shape, (x + 0.5f) / uiSize, (y + 0.5f) / uiSize), 0.0f, 1.0f);
  }
}

void plTerrainPattern::SetImage(plUInt32 uiWidth, plUInt32 uiHeight, plArrayPtr<const float> values)
{
  if (uiWidth == 0 || uiHeight == 0 || values.GetCount() < uiWidth * uiHeight)
  {
    m_uiWidth = m_uiHeight = 0;
    m_Values.Clear();
    return;
  }

  m_uiWidth = uiWidth;
  m_uiHeight = uiHeight;
  m_Values.SetCountUninitialized(uiWidth * uiHeight);
  for (plUInt32 i = 0; i < uiWidth * uiHeight; ++i)
    m_Values[i] = plMath::Clamp(values[i], 0.0f, 1.0f);
}

float plTerrainPattern::Sample(plVec2 vUv) const
{
  if (m_Values.IsEmpty())
    return 0.0f;

  // texel centres at (i + 0.5) / size, wrapping at the edges
  const float fx = (vUv.x - plMath::Floor(vUv.x)) * m_uiWidth - 0.5f;
  const float fy = (vUv.y - plMath::Floor(vUv.y)) * m_uiHeight - 0.5f;
  const float x0f = plMath::Floor(fx);
  const float y0f = plMath::Floor(fy);
  const float tx = fx - x0f;
  const float ty = fy - y0f;

  auto wrap = [](plInt32 i, plUInt32 uiSize)
  { return static_cast<plUInt32>((i % static_cast<plInt32>(uiSize) + static_cast<plInt32>(uiSize)) % static_cast<plInt32>(uiSize)); };

  const plUInt32 x0 = wrap(static_cast<plInt32>(x0f), m_uiWidth);
  const plUInt32 x1 = wrap(static_cast<plInt32>(x0f) + 1, m_uiWidth);
  const plUInt32 y0 = wrap(static_cast<plInt32>(y0f), m_uiHeight);
  const plUInt32 y1 = wrap(static_cast<plInt32>(y0f) + 1, m_uiHeight);

  const float a = m_Values[y0 * m_uiWidth + x0];
  const float b = m_Values[y0 * m_uiWidth + x1];
  const float c = m_Values[y1 * m_uiWidth + x0];
  const float d = m_Values[y1 * m_uiWidth + x1];
  return plMath::Lerp(plMath::Lerp(a, b, tx), plMath::Lerp(c, d, tx), ty);
}

float plTerrainPatternMapping::Evaluate(const plTerrainPattern& pattern, plVec2 vWorld, plVec2 vDabCenter, float fRadius) const
{
  const plVec2 vFrom = m_bTile ? vWorld : vWorld - vDabCenter;

  // into the pattern's frame: turn the point back by the rotation
  const float c = plMath::Cos(m_Rotation);
  const float s = plMath::Sin(m_Rotation);
  const plVec2 vLocal(c * vFrom.x + s * vFrom.y, -s * vFrom.x + c * vFrom.y);

  if (m_bTile)
    return pattern.Sample(vLocal / plMath::Max(m_fScale, 0.01f));

  // one copy, centred on the dab and m_fScale brush diameters across
  const float fSize = plMath::Max(2.0f * fRadius * m_fScale, 0.001f);
  const plVec2 vUv = vLocal / fSize + plVec2(0.5f);
  if (vUv.x < 0.0f || vUv.y < 0.0f || vUv.x > 1.0f || vUv.y > 1.0f)
    return 0.0f;
  return pattern.Sample(vUv);
}
