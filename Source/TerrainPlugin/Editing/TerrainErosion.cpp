#include <TerrainPlugin/TerrainPluginPCH.h>

#include <TerrainPlugin/Editing/TerrainErosion.h>

// clang-format off
PL_BEGIN_STATIC_REFLECTED_ENUM(plTerrainErosionType, 1)
  PL_ENUM_CONSTANT(plTerrainErosionType::Both),
  PL_ENUM_CONSTANT(plTerrainErosionType::Thermal),
  PL_ENUM_CONSTANT(plTerrainErosionType::Hydraulic),
PL_END_STATIC_REFLECTED_ENUM;
// clang-format on

namespace
{
  // droplets
  constexpr float s_fInertia = 0.1f;
  constexpr float s_fCapacity = 4.0f;
  constexpr float s_fMinSlope = 0.01f;
  constexpr float s_fErodeRate = 0.3f;
  constexpr float s_fEvaporation = 0.02f;
  constexpr float s_fGravity = 4.0f;
  constexpr plUInt32 s_uiMaxSteps = 32;
  constexpr plUInt32 s_uiMaxDroplets = 2000;

  /// A small PCG generator, the same on every platform.
  struct ErosionRandom
  {
    plUInt64 m_uiState;

    explicit ErosionRandom(plUInt32 uiSeed)
      : m_uiState(0x853c49e6748fea9bull ^ (static_cast<plUInt64>(uiSeed) * 0x9e3779b97f4a7c15ull))
    {
      Next();
    }

    plUInt32 Next()
    {
      const plUInt64 uiOld = m_uiState;
      m_uiState = uiOld * 6364136223846793005ull + 1442695040888963407ull;
      const plUInt32 uiShifted = static_cast<plUInt32>(((uiOld >> 18u) ^ uiOld) >> 27u);
      const plUInt32 uiRot = static_cast<plUInt32>(uiOld >> 59u);
      return (uiShifted >> uiRot) | (uiShifted << ((~uiRot + 1u) & 31u));
    }

    float NextFloat() { return static_cast<float>(Next() >> 8) / static_cast<float>(1u << 24); }
  };

  /// The four vertices around a point of the region and their bilinear share.
  struct Corners
  {
    plUInt32 m_Index[4];
    float m_fShare[4];
  };

  Corners GetCorners(const plTerrainHeightRegion& region, float x, float y)
  {
    const plUInt32 ix = static_cast<plUInt32>(x);
    const plUInt32 iy = static_cast<plUInt32>(y);
    const float fx = x - ix;
    const float fy = y - iy;

    Corners c;
    c.m_Index[0] = iy * region.m_uiWidth + ix;
    c.m_Index[1] = c.m_Index[0] + 1;
    c.m_Index[2] = c.m_Index[0] + region.m_uiWidth;
    c.m_Index[3] = c.m_Index[2] + 1;
    c.m_fShare[0] = (1.0f - fx) * (1.0f - fy);
    c.m_fShare[1] = fx * (1.0f - fy);
    c.m_fShare[2] = (1.0f - fx) * fy;
    c.m_fShare[3] = fx * fy;
    return c;
  }

  float SampleHeight(const plTerrainHeightRegion& region, const Corners& c)
  {
    float h = 0.0f;
    for (plUInt32 k = 0; k < 4; ++k)
      h += region.m_Heights[c.m_Index[k]] * c.m_fShare[k];
    return h;
  }

  /// Adds sediment to the corners that take part, by their share; returns how much went in.
  float Deposit(plTerrainHeightRegion& ref_region, const Corners& c, float fAmount)
  {
    float fShares = 0.0f;
    for (plUInt32 k = 0; k < 4; ++k)
      fShares += ref_region.m_Weights[c.m_Index[k]] > 0.0f ? c.m_fShare[k] : 0.0f;
    if (fShares <= 0.0f || fAmount <= 0.0f)
      return 0.0f;

    for (plUInt32 k = 0; k < 4; ++k)
    {
      if (ref_region.m_Weights[c.m_Index[k]] > 0.0f)
        ref_region.m_Heights[c.m_Index[k]] += fAmount * c.m_fShare[k] / fShares;
    }
    return fAmount;
  }

  /// Takes material from the corners by their share and weight; returns how much came out.
  float Erode(plTerrainHeightRegion& ref_region, const Corners& c, float fAmount)
  {
    float fTaken = 0.0f;
    for (plUInt32 k = 0; k < 4; ++k)
    {
      const float fTake = fAmount * c.m_fShare[k] * ref_region.m_Weights[c.m_Index[k]];
      ref_region.m_Heights[c.m_Index[k]] -= fTake;
      fTaken += fTake;
    }
    return fTaken;
  }
} // namespace

void plTerrainHeightRegion::Reset(plUInt32 uiWidth, plUInt32 uiHeight, float fSpacing, plVec2 vOrigin)
{
  m_uiWidth = uiWidth;
  m_uiHeight = uiHeight;
  m_fSpacing = fSpacing;
  m_vOrigin = vOrigin;
  m_Heights.Clear();
  m_Heights.SetCount(uiWidth * uiHeight, 0.0f);
  m_Weights.Clear();
  m_Weights.SetCount(uiWidth * uiHeight, 0.0f);
}

double plTerrainHeightRegion::ComputeMass() const
{
  double fMass = 0.0;
  for (plUInt32 i = 0; i < m_Heights.GetCount(); ++i)
  {
    if (m_Weights[i] > 0.0f)
      fMass += m_Heights[i];
  }
  return fMass;
}

void plTerrainErode(plTerrainHeightRegion& ref_region, const plTerrainErosionSettings& settings)
{
  if (settings.m_Type != plTerrainErosionType::Hydraulic)
    plTerrainErodeThermal(ref_region, settings);
  if (settings.m_Type != plTerrainErosionType::Thermal)
    plTerrainErodeHydraulic(ref_region, settings);
}

void plTerrainErodeThermal(plTerrainHeightRegion& ref_region, const plTerrainErosionSettings& settings)
{
  const plUInt32 w = ref_region.m_uiWidth;
  const plUInt32 h = ref_region.m_uiHeight;
  if (w < 2 || h < 2)
    return;

  const float fTalusHeight = plMath::Tan(settings.m_Talus) * ref_region.m_fSpacing;
  plDynamicArray<float> delta;
  delta.SetCount(w * h);

  const plInt32 offsets[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

  for (plUInt32 uiStep = 0; uiStep < settings.m_uiIterations; ++uiStep)
  {
    // every vertex reads the heights from before the step, so the order of the vertices does not matter
    for (float& d : delta)
      d = 0.0f;

    for (plUInt32 y = 0; y < h; ++y)
    {
      for (plUInt32 x = 0; x < w; ++x)
      {
        const plUInt32 i = y * w + x;
        const float wi = ref_region.m_Weights[i];
        if (wi <= 0.0f)
          continue;

        float fExcess[4] = {0, 0, 0, 0};
        float fTotal = 0.0f, fSteepest = 0.0f;
        for (plUInt32 n = 0; n < 4; ++n)
        {
          const plInt32 nx = static_cast<plInt32>(x) + offsets[n][0];
          const plInt32 ny = static_cast<plInt32>(y) + offsets[n][1];
          if (nx < 0 || ny < 0 || nx >= static_cast<plInt32>(w) || ny >= static_cast<plInt32>(h))
            continue;

          const plUInt32 j = ny * w + nx;
          if (ref_region.m_Weights[j] <= 0.0f)
            continue;

          const float fDrop = ref_region.m_Heights[i] - ref_region.m_Heights[j] - fTalusHeight;
          if (fDrop > 0.0f)
          {
            fExcess[n] = fDrop;
            fTotal += fDrop;
            fSteepest = plMath::Max(fSteepest, fDrop);
          }
        }

        if (fTotal <= 0.0f)
          continue;

        // a quarter of the steepest excess, shared by the lower neighbours: stable when neighbours move at once
        const float fMove = 0.25f * fSteepest;
        for (plUInt32 n = 0; n < 4; ++n)
        {
          if (fExcess[n] <= 0.0f)
            continue;

          const plUInt32 j = (y + offsets[n][1]) * w + (x + offsets[n][0]);
          const float m = fMove * fExcess[n] / fTotal * plMath::Min(wi, ref_region.m_Weights[j]);
          delta[i] -= m;
          delta[j] += m;
        }
      }
    }

    for (plUInt32 i = 0; i < w * h; ++i)
      ref_region.m_Heights[i] += delta[i];
  }
}

void plTerrainErodeHydraulic(plTerrainHeightRegion& ref_region, const plTerrainErosionSettings& settings)
{
  const plUInt32 w = ref_region.m_uiWidth;
  const plUInt32 h = ref_region.m_uiHeight;
  if (w < 3 || h < 3)
    return;

  plUInt32 uiActive = 0;
  for (float f : ref_region.m_Weights)
    uiActive += f > 0.0f ? 1 : 0;
  if (uiActive == 0)
    return;

  const plUInt32 uiDroplets = plMath::Clamp<plUInt32>(settings.m_uiIterations * uiActive / 24, 1, s_uiMaxDroplets);
  const float fDepositRate = 0.05f + 0.9f * plMath::Clamp(settings.m_fDeposition, 0.0f, 1.0f);
  const float fSpacing = ref_region.m_fSpacing;
  const float fMaxX = static_cast<float>(w - 1) - 0.001f;
  const float fMaxY = static_cast<float>(h - 1) - 0.001f;

  ErosionRandom random(settings.m_uiSeed);

  for (plUInt32 d = 0; d < uiDroplets; ++d)
  {
    // a start where the brush reaches
    float x = 0.0f, y = 0.0f;
    bool bStart = false;
    for (plUInt32 uiTry = 0; uiTry < 8 && !bStart; ++uiTry)
    {
      x = random.NextFloat() * fMaxX;
      y = random.NextFloat() * fMaxY;
      bStart = ref_region.m_Weights[static_cast<plUInt32>(y + 0.5f) * w + static_cast<plUInt32>(x + 0.5f)] > 0.0f;
    }
    if (!bStart)
      continue;

    plVec2 vDir = plVec2::MakeZero();
    float fSpeed = 1.0f, fWater = 1.0f, fSediment = 0.0f;
    Corners last = GetCorners(ref_region, x, y);

    for (plUInt32 uiStep = 0; uiStep < s_uiMaxSteps; ++uiStep)
    {
      const Corners c = GetCorners(ref_region, x, y);

      float fReach = 0.0f;
      for (plUInt32 k = 0; k < 4; ++k)
        fReach += ref_region.m_Weights[c.m_Index[k]] > 0.0f ? c.m_fShare[k] : 0.0f;
      if (fReach <= 0.0f)
        break;
      last = c;

      // the slope here, from the four corners
      const float* hs = ref_region.m_Heights.GetData();
      const float fx = x - plMath::Floor(x);
      const float fy = y - plMath::Floor(y);
      const plVec2 vGradient((hs[c.m_Index[1]] - hs[c.m_Index[0]]) * (1.0f - fy) + (hs[c.m_Index[3]] - hs[c.m_Index[2]]) * fy,
        (hs[c.m_Index[2]] - hs[c.m_Index[0]]) * (1.0f - fx) + (hs[c.m_Index[3]] - hs[c.m_Index[1]]) * fx);

      vDir = vDir * s_fInertia - vGradient * (1.0f - s_fInertia);
      const float fLength = vDir.GetLength();
      if (fLength < 0.0001f)
        break;
      vDir /= fLength;

      const float nx = x + vDir.x;
      const float ny = y + vDir.y;
      if (nx < 0.0f || ny < 0.0f || nx > fMaxX || ny > fMaxY)
        break;

      const float fHere = SampleHeight(ref_region, c);
      const float fDelta = SampleHeight(ref_region, GetCorners(ref_region, nx, ny)) - fHere;

      // how much sediment the water can carry: more when steep, fast and plentiful
      const float fCarry = plMath::Max(-fDelta, s_fMinSlope * fSpacing) * fSpeed * fWater * s_fCapacity;

      if (fSediment > fCarry || fDelta > 0.0f)
      {
        // uphill: fill the dip it came out of; else drop what is over the capacity
        const float fDrop = fDelta > 0.0f ? plMath::Min(fDelta, fSediment) : (fSediment - fCarry) * fDepositRate;
        fSediment -= Deposit(ref_region, c, fDrop);
      }
      else
      {
        // never dig deeper than the step down, so it does not leave a pit behind
        const float fTake = plMath::Min((fCarry - fSediment) * s_fErodeRate, -fDelta);
        fSediment += Erode(ref_region, c, fTake);
      }

      fSpeed = plMath::Sqrt(plMath::Max(0.01f, fSpeed * fSpeed - fDelta / fSpacing * s_fGravity));
      fWater *= 1.0f - s_fEvaporation;
      x = nx;
      y = ny;
    }

    // what is left settles where the droplet last was on the brush
    Deposit(ref_region, last, fSediment);
  }
}
