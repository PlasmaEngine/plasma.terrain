#include <TerrainTest/TerrainTestPCH.h>

// the engine's DLL-interface headers; the package build does not silence these as the engine's own build does
PL_WARNING_PUSH()
PL_WARNING_DISABLE_MSVC(4251)
PL_WARNING_DISABLE_MSVC(4201)
PL_WARNING_DISABLE_MSVC(4100)
#include <Core/World/World.h>
#include <Foundation/Threading/Thread.h>
#include <RendererCore/RenderWorld/RenderWorld.h>
#include <TerrainPlugin/TerrainSystem.h>
#include <TerrainPlugin/VoxelBufferLayout.h>
PL_WARNING_POP()

PL_CREATE_SIMPLE_TEST_GROUP(TerrainSystem);

namespace
{
  /// Walks the terrain systems as BeginRender does each frame (plTerrainSystem::OnRenderEvent, which then bakes on the
  /// GPU; this test has no device), reading each one's world, until stopped.
  class plTerrainRenderLoop : public plThread
  {
  public:
    plTerrainRenderLoop()
      : plThread("TerrainRenderLoop")
    {
    }

    plAtomicInteger32 m_iStop;
    plAtomicInteger32 m_iFrames;
    plAtomicInteger32 m_iVisited;

  private:
    virtual plUInt32 Run() override
    {
      while (m_iStop == 0)
      {
        plUInt32 uiVisited = 0;
        plTerrainSystem::ForEachTerrainSystem([&](plTerrainSystem& ref_terrain)
          {
            uiVisited += ref_terrain.GetWorld()->GetIndex() != plInvalidIndex ? 1 : 0;
          });

        m_iVisited.Add(static_cast<plInt32>(uiVisited));
        m_iFrames.Increment();
      }

      return 0;
    }
  };
} // namespace

PL_CREATE_SIMPLE_TEST(TerrainSystem, CreateWhileRendering)
{
  // A world's first heightfield creates its terrain system during the world update, which runs on the update task while
  // the main thread renders. Creating and destroying systems while BeginRender walks them must not race (the engine
  // process crashed in New Terrain when it did).
  plTerrainRenderLoop loop;
  loop.Start();

  // waves that fill the list and empty it again: the list allocates and frees its storage at both ends, which is when
  // an unguarded walk reads freed or not yet written memory
  constexpr plUInt32 uiWorlds = 32;
  constexpr plUInt32 uiWaves = 200;
  plUniquePtr<plWorld> worlds[uiWorlds];
  plUInt32 uiCreated = 0;

  for (plUInt32 uiWave = 0; uiWave < uiWaves; ++uiWave)
  {
    for (plUInt32 i = 0; i < uiWorlds; ++i)
    {
      plStringBuilder sName;
      sName.SetFormat("TerrainSystemStress{}", i);
      plWorldDesc desc(sName);
      worlds[i] = PL_DEFAULT_NEW(plWorld, desc);

      PL_LOCK(worlds[i]->GetWriteMarker());
      PL_TEST_BOOL(worlds[i]->GetOrCreateModule<plTerrainSystem>() != nullptr);
      ++uiCreated;
    }

    for (plUniquePtr<plWorld>& pWorld : worlds)
      pWorld.Clear();
  }

  loop.m_iStop.Set(1);
  loop.Join();

  PL_TEST_INT(uiCreated, uiWorlds * uiWaves);
  PL_TEST_BOOL(loop.m_iFrames > 0);
  PL_TEST_BOOL(loop.m_iVisited > 0);
}

PL_CREATE_SIMPLE_TEST(TerrainSystem, VoxelBufferSizing)
{
  using Layout = plVoxelBufferLayout;
  const plUInt64 budget = Layout::DefaultBudgetMiB * Layout::MiB;
  PL_TEST_BOOL(Layout::Compute(plTerrainResolution::Res32).Fits(budget));
  PL_TEST_BOOL(Layout::Compute(plTerrainResolution::Res64).Fits(budget));
  const auto standard = Layout::Compute(plTerrainResolution::Default);
  PL_TEST_BOOL(standard.Fits(budget));
  PL_TEST_INT(standard.GetTotalBytes(), 313331112ull);
  PL_TEST_BOOL(standard.Fits(standard.GetTotalBytes()));
  PL_TEST_BOOL(!standard.Fits(standard.GetTotalBytes() - 1));

  const auto large = Layout::Compute(plTerrainResolution::Res256);
  PL_TEST_BOOL(!large.Fits(budget));
  PL_TEST_BOOL(large.Fits(2351 * Layout::MiB));
  PL_TEST_BOOL(!large.Fits(2350 * Layout::MiB));
  const auto overflow = Layout::Compute(plTerrainResolution::Res512);
  PL_TEST_INT(overflow.m_uiVertexBytes, 8640364608ull);
  PL_TEST_INT(overflow.m_uiIndexBytes, 9720410184ull);
  PL_TEST_BOOL(!overflow.Fits(0xFFFFFFFFFFFFFFFFull));
  for (plUInt32 bad : {0u, 16u, 33u, 1024u, 0xFFFFFFFFu})
    PL_TEST_BOOL(!Layout::Compute(bad).Fits(0xFFFFFFFFFFFFFFFFull));

  const auto vertices = standard.m_uiVertexBytes;
  const auto indices = standard.m_uiIndexBytes;
  const auto triangles = static_cast<plUInt32>(indices / (3 * sizeof(plUInt32)));
  PL_TEST_BOOL(standard.FitsReadback(vertices, indices, triangles));
  PL_TEST_BOOL(standard.FitsReadback(vertices, 0, 0));
  PL_TEST_BOOL(!standard.FitsReadback(vertices - 1, indices, triangles));
  PL_TEST_BOOL(!standard.FitsReadback(vertices, indices - 1, triangles));
  PL_TEST_BOOL(!standard.FitsReadback(vertices, indices, triangles + 1));
  PL_TEST_BOOL(!standard.FitsReadback(vertices, indices, 0xFFFFFFFFu));
}

PL_CREATE_SIMPLE_TEST(TerrainSystem, VoxelCollisionReadback)
{
  plTerrainData_Voxel volume;
  volume.m_bDirty = false;
  volume.m_bCollisionEnabled = true;
  volume.m_bMeshDataReady = true;
  volume.m_bCollisionReadbackPending = true;
  volume.InvalidateCollision();
  PL_TEST_BOOL(!volume.m_bMeshDataReady);
  PL_TEST_BOOL(!volume.FinishCollisionReadback(true)); // superseded
  PL_TEST_BOOL(volume.m_bNeedsCollisionReadback);
  volume.m_bCollisionReadbackPending = true;
  PL_TEST_BOOL(!volume.FinishCollisionReadback(false)); // expired
  PL_TEST_BOOL(volume.m_bNeedsCollisionReadback);
  volume.m_bCollisionReadbackPending = true;
  PL_TEST_BOOL(volume.FinishCollisionReadback(true));
  volume.m_bCollisionReadbackPending = true;
  volume.m_bCollisionEnabled = false;
  volume.InvalidateCollision();
  PL_TEST_BOOL(!volume.FinishCollisionReadback(true));
  PL_TEST_BOOL(!volume.m_bNeedsCollisionReadback);
}
