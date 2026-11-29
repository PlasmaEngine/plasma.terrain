#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorPluginTerrain/Brushes/TerrainBrushAsset.h>
#include <EditorPluginTerrain/EditTools/TerrainThumbnails.h>
#include <Foundation/Algorithm/HashingUtils.h>
#include <Foundation/IO/OSFile.h>
#include <Texture/Image/Image.h>
#include <Texture/Image/ImageConversion.h>

namespace plTerrainThumbnailsDetail
{
  constexpr plUInt32 Size = 64;

  plString GetFolder()
  {
    plStringBuilder sFolder = plOSFile::GetTempDataFolder("PlasmaTerrain");
    sFolder.AppendPath("Thumbnails");
    plOSFile::CreateDirectoryStructure(sFolder).IgnoreResult();
    return sFolder;
  }

  /// Point-sampled to Size square: thumbnails only have to be recognisable.
  bool Shrink(const plImage& source, plImage& out_image)
  {
    plImage rgba;
    if (plImageConversion::Convert(source, rgba, plImageFormat::R8G8B8A8_UNORM_SRGB).Failed())
      return false;

    plImageHeader header;
    header.SetImageFormat(plImageFormat::R8G8B8A8_UNORM_SRGB);
    header.SetWidth(Size);
    header.SetHeight(Size);
    out_image.ResetAndAlloc(header);

    const plUInt32 w = rgba.GetWidth(), h = rgba.GetHeight();
    for (plUInt32 y = 0; y < Size; ++y)
    {
      for (plUInt32 x = 0; x < Size; ++x)
      {
        const plUInt8* pSrc = rgba.GetPixelPointer<plUInt8>(0, 0, 0, (x * w + w / 2) / Size, (y * h + h / 2) / Size);
        plUInt8* pDst = out_image.GetPixelPointer<plUInt8>(0, 0, 0, x, y);
        pDst[0] = pSrc[0];
        pDst[1] = pSrc[1];
        pDst[2] = pSrc[2];
        pDst[3] = 255;
      }
    }
    return true;
  }
} // namespace plTerrainThumbnailsDetail

plString plTerrainThumbnails::ForImage(plStringView sImageFile)
{
  using namespace plTerrainThumbnailsDetail;

  plFileStats stats;
  if (sImageFile.IsEmpty() || plOSFile::GetFileStats(sImageFile, stats).Failed())
    return {};

  // the name carries the file and its time, so a changed image gets a new thumbnail
  plStringBuilder sKey;
  sKey.SetFormat("{}|{}", sImageFile, stats.m_LastModificationTime.GetInt64(plSIUnitOfTime::Second));
  plStringBuilder sFile;
  sFile.SetFormat("{}/layer-{}.png", GetFolder(), plArgU(plHashingUtils::StringHash(sKey), 16, true, 16));
  if (plOSFile::ExistsFile(sFile))
    return sFile;

  plImage source, thumbnail;
  if (source.LoadFrom(sImageFile).Failed() || !Shrink(source, thumbnail) || thumbnail.SaveTo(sFile).Failed())
    return {};
  return sFile;
}

plString plTerrainThumbnails::ForBrush(const plTerrainBrushPreset& preset, plStringView sKey)
{
  using namespace plTerrainThumbnailsDetail;

  plStringBuilder sFile;
  sFile.SetFormat("{}/brush-{}.png", GetFolder(), plArgU(plHashingUtils::StringHash(sKey), 16, true, 16));
  if (plOSFile::ExistsFile(sFile))
    return sFile;

  plImage disc, thumbnail;
  plTerrainBrushAssetDocument::DrawThumbnail(preset, disc);
  if (!Shrink(disc, thumbnail) || thumbnail.SaveTo(sFile).Failed())
    return {};
  return sFile;
}
