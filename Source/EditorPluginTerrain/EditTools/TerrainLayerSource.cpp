#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/Assets/AssetCurator.h>
#include <EditorPluginTerrain/EditTools/TerrainLayerSource.h>
#include <EditorPluginTerrain/EditTools/TerrainThumbnails.h>
#include <Foundation/IO/OSFile.h>
#include <Foundation/Utilities/ConversionUtils.h>
#include <Texture/Image/Image.h>
#include <Texture/Image/ImageConversion.h>

namespace
{
  constexpr plUInt32 s_uiSlotCount = 32;

  /// Colours for layers the material says nothing about: distinct, and earthy enough to read as ground.
  constexpr plUInt8 s_FallbackColors[][3] = {
    {96, 132, 66}, {126, 94, 62}, {128, 126, 122}, {160, 150, 132}, {206, 184, 130}, {86, 68, 52}, {150, 140, 82}, {224, 228, 234},
    {70, 104, 88}, {150, 96, 70}, {104, 110, 128}, {176, 120, 92}, {120, 140, 96}, {98, 84, 110}, {188, 164, 104}, {66, 80, 96},
  };

  plColorGammaUB FallbackColor(plUInt8 uiIndex)
  {
    const plUInt8* c = s_FallbackColors[uiIndex % PL_ARRAY_SIZE(s_FallbackColors)];
    // the second round is a little lighter, so index 3 and 19 still differ
    const plUInt8 uiLift = static_cast<plUInt8>((uiIndex / PL_ARRAY_SIZE(s_FallbackColors)) * 24);
    return plColorGammaUB(static_cast<plUInt8>(plMath::Min(255, c[0] + uiLift)), static_cast<plUInt8>(plMath::Min(255, c[1] + uiLift)), static_cast<plUInt8>(plMath::Min(255, c[2] + uiLift)));
  }

  plString ReadText(plStringView sFile)
  {
    plOSFile file;
    if (file.Open(sFile, plFileOpenMode::Read).Failed())
      return {};

    plDataBuffer data;
    file.ReadAll(data);
    plStringBuilder s;
    s.SetSubString_ElementCount(reinterpret_cast<const char*>(data.GetData()), data.GetCount());
    return s;
  }

  plString GetAssetFile(plStringView sGuidOrPath)
  {
    if (sGuidOrPath.IsEmpty() || plAssetCurator::GetSingleton() == nullptr)
      return {};

    if (auto pAsset = plAssetCurator::GetSingleton()->FindSubAsset(sGuidOrPath))
      return pAsset->m_pAssetInfo->m_Path.GetAbsolutePath();

    return {};
  }

  /// The text between the quotes of `%Name{"..."}` in an asset file.
  plString FindString(plStringView sText, plStringView sName)
  {
    plStringBuilder sKey("%", sName, "{\"");
    const char* szStart = sText.FindSubString(sKey);
    if (szStart == nullptr)
      return {};

    szStart += sKey.GetElementCount();
    const char* szEnd = plStringView(szStart, sText.GetEndPointer()).FindSubString("\"");
    if (szEnd == nullptr)
      return {};

    return plStringView(szStart, szEnd);
  }

  /// The first integer of `%Name{i3{a,b}}` in an asset file, -1 when it is not there.
  plInt32 FindFirstInt(plStringView sText, plStringView sName)
  {
    plStringBuilder sKey("%", sName, "{i3{");
    const char* szStart = sText.FindSubString(sKey);
    if (szStart == nullptr)
      return -1;

    plInt32 iValue = -1;
    const char* szEnd = nullptr;
    if (plConversionUtils::StringToInt(plStringView(szStart + sKey.GetElementCount(), sText.GetEndPointer()), iValue, &szEnd).Failed())
      return -1;

    return iValue;
  }

  /// The strings of `%Name{ s{"..."} s{"..."} }` in an asset file.
  void FindStrings(plStringView sText, plStringView sName, plDynamicArray<plString>& out_strings)
  {
    plStringBuilder sKey("%", sName);
    const char* szStart = sText.FindSubString(sKey);
    if (szStart == nullptr)
      return;

    const char* szOpen = plStringView(szStart, sText.GetEndPointer()).FindSubString("{");
    if (szOpen == nullptr)
      return;

    plInt32 iDepth = 0;
    const char* szString = nullptr;
    for (const char* p = szOpen; p < sText.GetEndPointer(); ++p)
    {
      if (szString != nullptr)
      {
        if (*p == '"')
        {
          out_strings.PushBack(plStringView(szString, p));
          szString = nullptr;
        }
        continue;
      }

      if (*p == '"')
        szString = p + 1;
      else if (*p == '{')
        ++iDepth;
      else if (*p == '}' && --iDepth == 0)
        return;
    }
  }

  /// "Textures/Rock_02_albedo.png" -> "Rock 02".
  plString NameFromFile(plStringView sFile)
  {
    plStringBuilder sName = plPathUtils::GetFileName(sFile);
    for (const char* szSuffix : {"_albedo", "_basecolor", "_base_color", "_diffuse", "_diff", "_color", "_col", "_d"})
    {
      if (sName.EndsWith_NoCase(szSuffix))
      {
        sName.Shrink(0, plStringUtils::GetStringElementCount(szSuffix));
        break;
      }
    }
    sName.ReplaceAll("_", " ");
    sName.Trim(" ");
    return sName;
  }

  /// The average colour of an image file, read once per file per session.
  bool AverageColor(plStringView sFile, plColorGammaUB& out_color)
  {
    static plMap<plString, plColorGammaUB> s_Cache;
    if (auto it = s_Cache.Find(sFile); it.IsValid())
    {
      out_color = it.Value();
      return true;
    }

    plImage image;
    if (image.LoadFrom(sFile).Failed() || plImageConversion::Convert(image, image, plImageFormat::R8G8B8A8_UNORM_SRGB).Failed())
      return false;

    const plUInt32 uiWidth = image.GetWidth(), uiHeight = image.GetHeight();
    if (uiWidth == 0 || uiHeight == 0)
      return false;

    plUInt64 uiSum[3] = {};
    plUInt32 uiCount = 0;
    constexpr plUInt32 uiSteps = 24;
    for (plUInt32 y = 0; y < uiSteps; ++y)
    {
      for (plUInt32 x = 0; x < uiSteps; ++x)
      {
        const plUInt8* p = image.GetPixelPointer<plUInt8>(0, 0, 0, x * uiWidth / uiSteps, y * uiHeight / uiSteps);
        uiSum[0] += p[0];
        uiSum[1] += p[1];
        uiSum[2] += p[2];
        ++uiCount;
      }
    }

    out_color = plColorGammaUB(static_cast<plUInt8>(uiSum[0] / uiCount), static_cast<plUInt8>(uiSum[1] / uiCount), static_cast<plUInt8>(uiSum[2] / uiCount));
    s_Cache[sFile] = out_color;
    return true;
  }

  /// The heightfield material of today: up to 32 slots, each a pair of slices of the material's texture arrays
  /// (MaterialNTextureIndex: x on the ground, y on the sides). A slot is named after the base colour image of its ground
  /// slice, coloured by it.
  class plTerrainSlotLayerSource : public plTerrainLayerSource
  {
  public:
    explicit plTerrainSlotLayerSource(plStringView sMaterial)
    {
      const plString sMaterialText = ReadText(GetAssetFile(sMaterial));
      const plString sArrayText = ReadText(GetAssetFile(FindString(sMaterialText, "LayerBaseTexture")));

      plDynamicArray<plString> slices;
      FindStrings(sArrayText, "ArraySlices", slices);

      plStringBuilder sParam;
      for (plUInt32 i = 0; i < s_uiSlotCount; ++i)
      {
        plTerrainLayerInfo& info = m_Layers[i];
        info.m_uiIndex = static_cast<plUInt8>(i);

        sParam.SetFormat("Material{}TextureIndex", i);
        const plInt32 iSlice = FindFirstInt(sMaterialText, sParam);
        if (iSlice >= 0 && static_cast<plUInt32>(iSlice) < slices.GetCount() && !slices[iSlice].IsEmpty())
        {
          plStringBuilder sAbsolute = slices[iSlice];
          plEditorApp::GetSingleton()->MakeDataDirectoryRelativePathAbsolute(sAbsolute);

          info.m_sTexture = sAbsolute;
          info.m_sThumbnail = plTerrainThumbnails::ForImage(sAbsolute);
          info.m_sName = NameFromFile(sAbsolute);
          if (AverageColor(sAbsolute, info.m_Swatch))
            continue;
        }

        if (info.m_sName.IsEmpty())
        {
          plStringBuilder sName;
          sName.SetFormat("Layer {}", i);
          info.m_sName = sName;
        }
        info.m_Swatch = FallbackColor(static_cast<plUInt8>(i));
      }
    }

    virtual plUInt32 GetLayerCount() const override { return s_uiSlotCount; }

    virtual plTerrainLayerInfo GetLayer(plUInt8 uiIndex) const override
    {
      if (uiIndex < s_uiSlotCount)
        return m_Layers[uiIndex];

      plTerrainLayerInfo info;
      info.m_uiIndex = uiIndex;
      info.m_sName = "Hole";
      info.m_Swatch = plColorGammaUB(20, 20, 20);
      return info;
    }

  private:
    plTerrainLayerInfo m_Layers[s_uiSlotCount];
  };
} // namespace

plUniquePtr<plTerrainLayerSource> plTerrainLayerSource::Create(plStringView sMaterial)
{
  // a material built from the material layer stack (PR #176) gets its own source here
  return PL_DEFAULT_NEW(plTerrainSlotLayerSource, sMaterial);
}
