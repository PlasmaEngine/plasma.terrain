// Standalone test. Build with c++ -std=c++20 -ISource Tests/TerrainTileSave.cpp
#include <EditorPluginTerrain/EditTools/TerrainTileSave.h>

#include <array>
#include <cassert>

namespace
{
  struct Status
  {
    int error = 0;
    bool Succeeded() const { return error == 0; }
    bool Failed() const { return !Succeeded(); }
  };

  struct Batch
  {
    std::array<int, 4> source{0, 1, 2, 3};
    std::array<int, 4> cooked{0, 1, 2, 3};
    unsigned failStage = 0;
    unsigned failReplacement = 4;
    unsigned failTransform = 4;
    unsigned failRestore = 4;
    unsigned replaced = 0;
    unsigned transformed = 0;
    unsigned restored = 0;

    unsigned Count() const { return source.size(); }
    Status Stage() { return {failStage ? 1 : 0}; }
    Status Replace(unsigned i)
    {
      if (i == failReplacement)
        return {2};
      ++replaced;
      source[i] += 10;
      return {};
    }
    Status Transform(unsigned i)
    {
      assert(replaced == Count());
      ++transformed;
      cooked[i] = source[i]; // an asset can change its output and still report failure
      return {i == failTransform ? 3 : 0};
    }
    Status Restore(unsigned i)
    {
      ++restored;
      assert(i == replaced - restored);
      if (i == failRestore)
        return {4};
      source[i] -= 10;
      return {};
    }
    void RefreshRestored(unsigned i)
    {
      assert(restored == replaced);
      cooked[i] = source[i];
    }
  };
}

int main()
{
  const Batch initial;
  Batch batch;
  batch.failStage = 1;
  assert(plTerrainEditing::CommitTileFiles(batch).error == 1);
  assert(batch.replaced == 0 && batch.transformed == 0);
  for (unsigned i = 0; i < batch.Count(); ++i)
  {
    batch = initial;
    batch.failReplacement = i;
    assert(plTerrainEditing::CommitTileFiles(batch).error == 2);
    assert(batch.source == initial.source && batch.cooked == initial.cooked);
    assert(batch.transformed == 0 && batch.restored == i);
    batch = initial;
    batch.failTransform = i;
    assert(plTerrainEditing::CommitTileFiles(batch).error == 3);
    assert(batch.source == initial.source && batch.cooked == initial.cooked);
    assert(batch.transformed == i + 1 && batch.restored == batch.Count());
  }

  batch = initial;
  batch.failTransform = 3;
  batch.failRestore = 1;
  assert(plTerrainEditing::CommitTileFiles(batch).error == 4);
  assert(batch.restored == batch.Count()); // continue restoring the other sources

  batch = initial;
  assert(plTerrainEditing::CommitTileFiles(batch).Succeeded());
  assert(batch.replaced == batch.Count() && batch.transformed == batch.Count());
  assert(batch.source == batch.cooked && batch.restored == 0);
}
