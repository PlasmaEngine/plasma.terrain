#include <TerrainTest/TerrainTestPCH.h>

PL_WARNING_PUSH()
PL_WARNING_DISABLE_MSVC(4251)
PL_WARNING_DISABLE_MSVC(4201)
PL_WARNING_DISABLE_MSVC(4100)
#include <TerrainPlugin/TerrainSystem.h>
PL_WARNING_POP()

PL_CREATE_SIMPLE_TEST_GROUP(HeightfieldLifecycle);

PL_CREATE_SIMPLE_TEST(HeightfieldLifecycle, Retirement)
{
  for (plUInt32 count : {1u, 9u, 16u, 17u, 65u})
  {
    plHeightfieldRetirements queue;
    for (plUInt32 i = 0; i < count; ++i)
    {
      plUInt32 caller = i;
      queue.Queue(caller);
      PL_TEST_INT(caller, plInvalidIndex);
      queue.Queue(caller);
    }

    plUInt32 released = 0;
    queue.Drain([&](plUInt32 i) {
      PL_TEST_INT(i, released);
      ++released;
      if (i == 0)
      {
        plUInt32 next = count;
        queue.Queue(next);
      }
    });
    PL_TEST_INT(released, count);
    queue.Drain([&](plUInt32 i) {
      PL_TEST_INT(i, count);
      ++released;
    });
    queue.Drain([&](plUInt32) { ++released; });
    PL_TEST_INT(released, count + 1);
  }
}

PL_CREATE_SIMPLE_TEST(HeightfieldLifecycle, ToggleAndReplace)
{
  plTerrainData_Heightfield patch;
  patch.m_bDirty = false;
  patch.SetColliderEnabled(true);
  patch.m_bColliderUpToDate = true;
  patch.SetColliderEnabled(true);
  PL_TEST_BOOL(!patch.NeedsColliderCopy());
  patch.SetColliderEnabled(false);
  PL_TEST_BOOL(!patch.NeedsColliderCopy());
  patch.SetColliderEnabled(true);
  PL_TEST_BOOL(patch.NeedsColliderCopy());

  patch.m_bReadbackPending = true;
  patch.InvalidateCollider();
  PL_TEST_BOOL(!patch.NeedsColliderCopy());
  PL_TEST_BOOL(!patch.FinishColliderCopy(true)); // old generation
  PL_TEST_BOOL(patch.NeedsColliderCopy());
  patch.m_bReadbackPending = true;
  PL_TEST_BOOL(!patch.FinishColliderCopy(false)); // expired
  PL_TEST_BOOL(patch.NeedsColliderCopy());
  patch.m_bReadbackPending = true;
  PL_TEST_BOOL(patch.FinishColliderCopy(true));
  PL_TEST_BOOL(patch.NeedsColliderCopy()); // either lock can still fail
  patch.m_bColliderDataReady = true;
  PL_TEST_BOOL(!patch.NeedsColliderCopy());
  patch.SetColliderEnabled(false);
  PL_TEST_BOOL(!patch.m_bColliderDataReady);
}

PL_CREATE_SIMPLE_TEST(HeightfieldLifecycle, PaddedGrid)
{
  for (plUInt32 cells : {32u, 64u, 128u, 256u, 512u})
  {
    const plHeightfieldCollisionGrid grid(cells);
    const plUInt32 n = grid.m_uiSide;
    PL_TEST_INT(n % 4, 0);
    const plUInt32 samples = (cells + 9) * (cells + 9);
    PL_TEST_BOOL(grid.HasCompleteReadback(samples * 4, samples * 8));
    PL_TEST_BOOL(!grid.HasCompleteReadback(samples * 4 - 1, samples * 8));
    PL_TEST_BOOL(!grid.HasCompleteReadback(samples * 4, samples * 8 - 1));
    PL_TEST_BOOL(grid.IsHole(0, 0xFF));
    for (plUInt32 mirror = 0; mirror < 4; ++mirror)
    {
      plUInt32 visible = 0;
      for (plUInt32 y = 0; y < n; ++y)
      {
        for (plUInt32 x = 0; x < n; ++x)
        {
          const plUInt32 index = grid.SourceIndex(x, y, (mirror & 1) != 0, (mirror & 2) != 0);
          if (!grid.IsHole(index, 0))
            ++visible;
        }
      }
      PL_TEST_INT(visible, (cells + 1) * (cells + 1));
    }
  }
}
