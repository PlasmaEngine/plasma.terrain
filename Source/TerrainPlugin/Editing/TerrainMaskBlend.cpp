#include <TerrainPlugin/TerrainPluginPCH.h>

#include <TerrainPlugin/Editing/TerrainMaskBlend.h>

namespace
{
  // the constants of HeightfieldTerrainMaterial.plShader
  constexpr float s_fBlendWarp = 0.35f;
  constexpr float s_fBlendHeight = 0.5f;
  constexpr float s_fBlendDepth = 0.25f;
  constexpr plUInt32 s_uiNumLayers = 32;
  constexpr plUInt32 s_uiMaxCandidates = 12;

  float Quintic(float f)
  {
    return f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
  }

  float BlendHash(float x, float y)
  {
    const float s = plMath::Sin(plAngle::MakeFromRadian(x * 127.1f + y * 311.7f)) * 43758.5453f;
    return s - plMath::Floor(s);
  }

  struct Candidates
  {
    plUInt8 m_Ids[s_uiMaxCandidates];
    float m_Weights[s_uiMaxCandidates];
    plUInt32 m_uiCount = 0;

    void Add(plUInt32 uiLayer, float fWeight)
    {
      if (fWeight <= 0.0f)
        return;

      // ids past the material's layer table use its last entry, as in the shader
      const plUInt8 uiId = static_cast<plUInt8>(plMath::Min(uiLayer, s_uiNumLayers - 1));
      for (plUInt32 i = 0; i < m_uiCount; ++i)
      {
        if (m_Ids[i] == uiId)
        {
          m_Weights[i] += fWeight;
          return;
        }
      }

      m_Ids[m_uiCount] = uiId;
      m_Weights[m_uiCount] = fWeight;
      ++m_uiCount;
    }

    void AddPacked(plUInt64 uiPacked, float fSampleWeight)
    {
      for (plUInt32 s = 0; s < 3; ++s)
      {
        const plUInt32 uiLayer = static_cast<plUInt32>((uiPacked >> (8 * s)) & 0xFFu);
        const float fWeight = static_cast<float>((uiPacked >> (24 + 8 * s)) & 0xFFu) / 255.0f;
        Add(uiLayer, fWeight * fSampleWeight);
      }
    }
  };
} // namespace

float plTerrainMaskBlendResult::GetWeight(plUInt8 uiLayer) const
{
  float fWeight = 0.0f;
  for (plUInt32 i = 0; i < 3; ++i)
  {
    if (m_uiLayers[i] == uiLayer)
      fWeight += m_fWeights[i];
  }
  return fWeight;
}

float plTerrainBlendNoise(plVec2 vPosition)
{
  const float ix = plMath::Floor(vPosition.x);
  const float iy = plMath::Floor(vPosition.y);
  const float ux = Quintic(vPosition.x - ix);
  const float uy = Quintic(vPosition.y - iy);

  const float a = BlendHash(ix, iy);
  const float b = BlendHash(ix + 1.0f, iy);
  const float c = BlendHash(ix, iy + 1.0f);
  const float d = BlendHash(ix + 1.0f, iy + 1.0f);
  return plMath::Lerp(plMath::Lerp(a, b, ux), plMath::Lerp(c, d, ux), uy);
}

plVec2 plTerrainBlendWarpGridPos(plVec2 vGridPos, plVec2 vWorldXY, float fCellsPerSide)
{
  constexpr float fFrequency = 0.6f;
  const plVec2 vNoisePos = vWorldXY * fFrequency;
  const plVec2 vWarp(plTerrainBlendNoise(vNoisePos) - 0.5f, plTerrainBlendNoise(vNoisePos + plVec2(17.0f, 9.0f)) - 0.5f);

  const float fToBorder = plMath::Min(plMath::Min(vGridPos.x, fCellsPerSide - vGridPos.x), plMath::Min(vGridPos.y, fCellsPerSide - vGridPos.y));
  const float fBorder = plMath::Clamp(fToBorder, 0.0f, 1.0f);

  const plVec2 vMoved = vGridPos + vWarp * (2.0f * s_fBlendWarp * fBorder);
  return plVec2(plMath::Clamp(vMoved.x, 0.0f, fCellsPerSide), plMath::Clamp(vMoved.y, 0.0f, fCellsPerSide));
}

plTerrainMaskBlendResult plTerrainBlendMask(const plUInt64 corners[4], plVec2 vFrac, plArrayPtr<const float> layerHeights)
{
  const float fx = Quintic(plMath::Clamp(vFrac.x, 0.0f, 1.0f));
  const float fy = Quintic(plMath::Clamp(vFrac.y, 0.0f, 1.0f));

  Candidates candidates;
  candidates.AddPacked(corners[0], (1.0f - fx) * (1.0f - fy));
  candidates.AddPacked(corners[1], fx * (1.0f - fy));
  candidates.AddPacked(corners[2], (1.0f - fx) * fy);
  candidates.AddPacked(corners[3], fx * fy);

  // the four strongest, strongest first; ties keep the earlier candidate in front, as the shader's strict compares do
  plUInt8 top[4] = {0, 0, 0, 0};
  float topW[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  for (plUInt32 c = 0; c < candidates.m_uiCount; ++c)
  {
    const float w = candidates.m_Weights[c];
    for (plUInt32 slot = 0; slot < 4; ++slot)
    {
      if (w > topW[slot])
      {
        for (plUInt32 j = 3; j > slot; --j)
        {
          topW[j] = topW[j - 1];
          top[j] = top[j - 1];
        }
        topW[slot] = w;
        top[slot] = candidates.m_Ids[c];
        break;
      }
    }
  }

  plTerrainMaskBlendResult res;
  float w[3];
  float fTotal = 0.0f;
  for (plUInt32 i = 0; i < 3; ++i)
  {
    res.m_uiLayers[i] = top[i];
    w[i] = plMath::Max(topW[i] - topW[3], 0.0f);
    fTotal += w[i];
  }

  if (fTotal > 0.001f)
  {
    for (float& f : w)
      f /= fTotal;
  }
  else
  {
    w[0] = 1.0f;
    w[1] = 0.0f;
    w[2] = 0.0f;
  }

  if (w[1] > 0.0f)
  {
    float lifted[3];
    float fHighest = -1.0f;
    for (plUInt32 i = 0; i < 3; ++i)
    {
      const float fHeight = res.m_uiLayers[i] < layerHeights.GetCount() ? layerHeights[res.m_uiLayers[i]] : 0.0f;
      lifted[i] = w[i] + fHeight * s_fBlendHeight;
      fHighest = plMath::Max(fHighest, lifted[i]);
    }

    const float fThreshold = fHighest - s_fBlendDepth;
    float blended[3];
    fTotal = 0.0f;
    for (plUInt32 i = 0; i < 3; ++i)
    {
      blended[i] = plMath::Max(lifted[i] - fThreshold, 0.0f) * plMath::Clamp(w[i] * 8.0f, 0.0f, 1.0f);
      fTotal += blended[i];
    }

    if (fTotal > 0.0001f)
    {
      for (plUInt32 i = 0; i < 3; ++i)
        w[i] = blended[i] / fTotal;
    }
  }

  for (plUInt32 i = 0; i < 3; ++i)
    res.m_fWeights[i] = w[i];

  return res;
}
