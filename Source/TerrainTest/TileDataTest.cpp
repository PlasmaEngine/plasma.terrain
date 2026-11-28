#include <TerrainTest/TerrainTestPCH.h>

#include <Foundation/IO/MemoryStream.h>
#include <Texture/Image/Formats/ImageFileFormat.h>
#include <Texture/Image/Image.h>

PL_CREATE_SIMPLE_TEST_GROUP(TerrainTile);

namespace
{
  plTerrainTileData MakeTile(plUInt32 uiCells, float fSeed)
  {
    plTerrainTileData tile;
    tile.Reset(uiCells);
    for (plUInt32 y = 0; y <= uiCells; ++y)
      for (plUInt32 x = 0; x <= uiCells; ++x)
        tile.SetHeight(x, y, fSeed + x * 0.37f - y * 0.21f + ((x * 7 + y * 13) % 5) * 0.11f);
    return tile;
  }

  /// Writes the image to DDS in memory (the lossless input image data assets take) and reads it back as plImageDataResource holds images: as plColor.
  plResult RoundTripDds(const plImage& image, plImage& out_image)
  {
    plDefaultMemoryStreamStorage storage;
    plMemoryStreamWriter writer(&storage);
    PL_SUCCEED_OR_RETURN(plImageFileFormat::GetWriterFormat("dds")->WriteImage(writer, image, "dds"));

    plMemoryStreamReader reader(&storage);
    PL_SUCCEED_OR_RETURN(plImageFileFormat::GetReaderFormat("dds")->ReadImage(reader, out_image, "dds"));
    return out_image.Convert(plImageFormat::R32G32B32A32_FLOAT);
  }
} // namespace

PL_CREATE_SIMPLE_TEST(TerrainTile, LayerTexels)
{
  // every index and weight survives the texel encoding
  for (plUInt32 uiIndex = 0; uiIndex < 256; uiIndex += 17)
  {
    for (plUInt32 uiWeight = 0; uiWeight < 256; uiWeight += 15)
    {
      const plUInt8 indices[3] = {static_cast<plUInt8>(uiIndex), static_cast<plUInt8>(255 - uiIndex), 31};
      const plUInt8 weights[3] = {static_cast<plUInt8>(uiWeight), static_cast<plUInt8>(255 - uiWeight), 0};
      const plUInt64 uiPacked = plTerrainTileData::PackLayers(indices, weights);
      PL_TEST_INT(plTerrainTileData::DecodeLayerTexel(plTerrainTileData::EncodeLayerTexel(uiPacked)), uiPacked);
    }
  }
}

PL_CREATE_SIMPLE_TEST(TerrainTile, ImageRoundTrip)
{
  const plUInt32 uiCells = 64;
  const float fHeightScale = 40.0f;

  plTerrainTileData tile = MakeTile(uiCells, 5.0f);
  tile.EnsureLayers(1);
  {
    plTerrainBrushStamp stamp;
    stamp.m_Op = plTerrainBrushOp::Paint;
    stamp.m_vCenter = plVec2(20.0f, 30.0f);
    stamp.m_fRadius = 9.0f;
    stamp.m_fStrength = 0.6f;
    stamp.m_uiLayer = 12;
    plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp);

    stamp.m_Op = plTerrainBrushOp::Hole;
    stamp.m_vCenter = plVec2(50.0f, 50.0f);
    stamp.m_fRadius = 3.0f;
    plTerrainApplyStamp(tile, plVec2::MakeZero(), 1.0f, stamp);
  }

  plVec2 vOffset, vSize;
  plTerrainTileData::GetTexelCenteredRect(uiCells, vOffset, vSize);

  PL_TEST_BLOCK(plTestBlock::Enabled, "Heights")
  {
    plImage heights;
    tile.WriteHeights(heights, fHeightScale);
    PL_TEST_INT(heights.GetWidth(), uiCells + 1);

    plImage loaded;
    PL_TEST_BOOL(RoundTripDds(heights, loaded).Succeeded());

    plTerrainTileData read;
    read.Reset(uiCells);
    read.ReadHeights(loaded, vOffset, vSize, fHeightScale);

    for (plUInt32 i = 0; i < tile.GetHeights().GetCount(); ++i)
      PL_TEST_FLOAT(read.GetHeights()[i], tile.GetHeights()[i], 0.00001f);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Layers are exact")
  {
    plImage layers;
    tile.WriteLayers(layers);

    plImage loaded;
    PL_TEST_BOOL(RoundTripDds(layers, loaded).Succeeded());

    plTerrainTileData read;
    read.Reset(uiCells);
    read.ReadLayers(loaded, vOffset, vSize);

    PL_TEST_BOOL(read.HasLayers());
    for (plUInt32 i = 0; i < tile.GetLayers().GetCount(); ++i)
      PL_TEST_INT(read.GetLayers()[i], tile.GetLayers()[i]);

    PL_TEST_BOOL(read.IsHole(50, 50));
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Hash")
  {
    plTerrainTileData copy = tile;
    PL_TEST_INT(copy.ComputeHash(), tile.ComputeHash());
    copy.SetHeight(3, 3, copy.GetHeight(3, 3) + 0.001f);
    PL_TEST_BOOL(copy.ComputeHash() != tile.ComputeHash());
  }
}

PL_CREATE_SIMPLE_TEST(TerrainTile, StoredSourceBorders)
{
  const plUInt32 uiCells = 32;
  const plUInt32 V = uiCells + 1;
  const plUInt32 S = uiCells + 9;

  // a 3x3 terrain sampled from one continuous function: tile (tx, ty) covers [tx*32, tx*32+32]
  plTerrainTileData tiles[3][3];
  for (plUInt32 ty = 0; ty < 3; ++ty)
  {
    for (plUInt32 tx = 0; tx < 3; ++tx)
    {
      tiles[ty][tx].Reset(uiCells);
      for (plUInt32 y = 0; y < V; ++y)
        for (plUInt32 x = 0; x < V; ++x)
          tiles[ty][tx].SetHeight(x, y, (tx * uiCells + x) * 0.5f + (ty * uiCells + y) * 0.25f);
    }
  }

  plDynamicArray<float> stored;
  stored.SetCountUninitialized(S * S);

  PL_TEST_BLOCK(plTestBlock::Enabled, "All neighbours: the rings continue the terrain")
  {
    plTerrainTileNeighbours neighbours;
    for (plUInt32 y = 0; y < 3; ++y)
      for (plUInt32 x = 0; x < 3; ++x)
        neighbours.m_pTiles[y][x] = &tiles[y][x];

    plTerrainBuildStoredSource(neighbours, stored, {});

    for (plUInt32 sy = 0; sy < S; ++sy)
    {
      for (plUInt32 sx = 0; sx < S; ++sx)
      {
        const float fExpected = (uiCells + static_cast<float>(sx) - 4.0f) * 0.5f + (uiCells + static_cast<float>(sy) - 4.0f) * 0.25f;
        PL_TEST_FLOAT(stored[sy * S + sx], fExpected, 0.0001f);
      }
    }
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "No neighbours: the edge repeats (as before)")
  {
    plTerrainTileNeighbours neighbours;
    neighbours.m_pTiles[1][1] = &tiles[1][1];

    plTerrainBuildStoredSource(neighbours, stored, {});

    for (plUInt32 sy = 0; sy < S; ++sy)
    {
      for (plUInt32 sx = 0; sx < S; ++sx)
      {
        const plUInt32 x = static_cast<plUInt32>(plMath::Clamp(static_cast<plInt32>(sx) - 4, 0, static_cast<plInt32>(V) - 1));
        const plUInt32 y = static_cast<plUInt32>(plMath::Clamp(static_cast<plInt32>(sy) - 4, 0, static_cast<plInt32>(V) - 1));
        PL_TEST_FLOAT(stored[sy * S + sx], tiles[1][1].GetHeight(x, y), 0.0f);
      }
    }
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Missing diagonal falls back to the side neighbour; height offsets apply")
  {
    plTerrainTileNeighbours neighbours;
    neighbours.m_pTiles[1][1] = &tiles[1][1];
    neighbours.m_pTiles[1][2] = &tiles[1][2];  // +X only
    neighbours.m_fHeightOffset[1][2] = 100.0f; // its origin is 100 m higher

    plTerrainBuildStoredSource(neighbours, stored, {});

    // ring beyond +X, inside the Y range: from the neighbour, plus its offset
    PL_TEST_FLOAT(stored[(4 + 10) * S + (4 + uiCells + 2)], tiles[1][2].GetHeight(2, 10) + 100.0f, 0.0001f);
    // corner beyond +X and +Y: the +X neighbour with Y clamped
    PL_TEST_FLOAT(stored[(S - 1) * S + (S - 1)], tiles[1][2].GetHeight(4, uiCells) + 100.0f, 0.0001f);
    // beyond -X: no neighbour, edge repeats
    PL_TEST_FLOAT(stored[(4 + 10) * S + 0], tiles[1][1].GetHeight(0, 10), 0.0f);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Layers follow the heights; a neighbour without layers repeats the edge")
  {
    tiles[1][1].EnsureLayers(3);
    tiles[1][0].EnsureLayers(6);

    plTerrainTileNeighbours neighbours;
    neighbours.m_pTiles[1][1] = &tiles[1][1];
    neighbours.m_pTiles[1][0] = &tiles[1][0];
    neighbours.m_pTiles[1][2] = &tiles[1][2]; // no layers

    plDynamicArray<plUInt64> mask;
    mask.SetCountUninitialized(S * S);
    plTerrainBuildStoredSource(neighbours, stored, mask);

    plUInt8 indices[3], weights[3];
    plTerrainTileData::UnpackLayers(mask[(4 + 5) * S + 1], indices, weights);
    PL_TEST_INT(indices[0], 6);
    plTerrainTileData::UnpackLayers(mask[(4 + 5) * S + (S - 2)], indices, weights);
    PL_TEST_INT(indices[0], 3);
  }
}
