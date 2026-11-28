#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorFramework/Assets/AssetCurator.h>
#include <EditorPluginTerrain/Brushes/TerrainBrushPatterns.h>
#include <Foundation/IO/OSFile.h>
#include <Texture/Image/Image.h>
#include <Texture/Image/ImageConversion.h>

namespace
{
  constexpr plUInt32 s_uiMaxPatternSize = 512;

  struct CachedPattern
  {
    plTimestamp m_Modified;
    plTerrainPattern m_Pattern;
  };

  plMap<plString, CachedPattern> s_PatternCache;

  /// The absolute path of a texture asset's first input image, or empty.
  plString GetTextureSourceImage(plStringView sTextureAsset)
  {
    if (sTextureAsset.IsEmpty() || plAssetCurator::GetSingleton() == nullptr)
      return {};

    auto pAsset = plAssetCurator::GetSingleton()->FindSubAsset(sTextureAsset);
    if (!pAsset)
      return {};

    plOSFile file;
    if (file.Open(pAsset->m_pAssetInfo->m_Path.GetAbsolutePath(), plFileOpenMode::Read).Failed())
      return {};

    plDataBuffer data;
    file.ReadAll(data);
    const plStringView sText(reinterpret_cast<const char*>(data.GetData()), reinterpret_cast<const char*>(data.GetData()) + data.GetCount());

    const char* szKey = "%Input1{\"";
    const char* szStart = sText.FindSubString(szKey);
    if (szStart == nullptr)
      return {};
    szStart += plStringUtils::GetStringElementCount(szKey);
    const char* szEnd = plStringView(szStart, sText.GetEndPointer()).FindSubString("\"");
    if (szEnd == nullptr || szEnd == szStart)
      return {};

    plStringBuilder sImage(plStringView(szStart, szEnd));
    if (!plEditorApp::GetSingleton()->MakeDataDirectoryRelativePathAbsolute(sImage))
    {
      // inputs are often relative to the asset file
      plStringBuilder sNextToAsset = pAsset->m_pAssetInfo->m_Path.GetAbsolutePath();
      sNextToAsset.PathParentDirectory();
      sNextToAsset.AppendPath(plStringView(szStart, szEnd));
      sImage = sNextToAsset;
    }
    return sImage;
  }

  bool LoadImagePattern(plStringView sFile, plTerrainPattern& out_pattern)
  {
    plFileStats stats;
    if (plOSFile::GetFileStats(sFile, stats).Failed())
      return false;

    if (auto it = s_PatternCache.Find(sFile); it.IsValid() && it.Value().m_Modified.Compare(stats.m_LastModificationTime, plTimestamp::CompareMode::Identical))
    {
      out_pattern = it.Value().m_Pattern;
      return true;
    }

    plImage image;
    if (image.LoadFrom(sFile).Failed() || plImageConversion::Convert(image, image, plImageFormat::R8G8B8A8_UNORM).Failed())
      return false;

    const plUInt32 uiSrcW = image.GetWidth(), uiSrcH = image.GetHeight();
    if (uiSrcW == 0 || uiSrcH == 0)
      return false;

    // alpha when the image uses it, else luminance
    bool bAlpha = false;
    for (plUInt32 y = 0; y < uiSrcH && !bAlpha; y += plMath::Max(1u, uiSrcH / 64))
      for (plUInt32 x = 0; x < uiSrcW && !bAlpha; x += plMath::Max(1u, uiSrcW / 64))
        bAlpha = image.GetPixelPointer<plUInt8>(0, 0, 0, x, y)[3] < 250;

    const plUInt32 uiW = plMath::Min(uiSrcW, s_uiMaxPatternSize);
    const plUInt32 uiH = plMath::Min(uiSrcH, s_uiMaxPatternSize);
    plDynamicArray<float> values;
    values.SetCountUninitialized(uiW * uiH);
    for (plUInt32 y = 0; y < uiH; ++y)
    {
      for (plUInt32 x = 0; x < uiW; ++x)
      {
        const plUInt8* p = image.GetPixelPointer<plUInt8>(0, 0, 0, x * uiSrcW / uiW, y * uiSrcH / uiH);
        values[y * uiW + x] = bAlpha ? p[3] / 255.0f : (0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]) / 255.0f;
      }
    }

    out_pattern.SetImage(uiW, uiH, values);

    CachedPattern& cached = s_PatternCache[sFile];
    cached.m_Modified = stats.m_LastModificationTime;
    cached.m_Pattern = out_pattern;
    return true;
  }
} // namespace

bool plTerrainBuildPattern(const plTerrainBrushPreset& preset, plTerrainPattern& out_pattern)
{
  if (preset.m_PatternShape == plTerrainPatternShape::Image)
  {
    const plString sImage = GetTextureSourceImage(preset.m_sPatternTexture);
    if (!sImage.IsEmpty() && LoadImagePattern(sImage, out_pattern))
      return true;

    out_pattern.MakeBuiltIn(plTerrainPatternShape::Cells);
    return false;
  }

  out_pattern.MakeBuiltIn(preset.m_PatternShape);
  return true;
}
