#include <EditorPluginTerrain/EditorPluginTerrainPCH.h>

#include <EditorPluginTerrain/Commands/TerrainTileEditCommand.h>
#include <EditorPluginTerrain/EditTools/TerrainTileStore.h>
#include <Foundation/IO/MemoryStream.h>

// clang-format off
PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plTerrainTileEditCommand, 1, plRTTIDefaultAllocator<plTerrainTileEditCommand>)
{
  PL_BEGIN_PROPERTIES
  {
    PL_MEMBER_PROPERTY("Component", m_Component),
    PL_MEMBER_PROPERTY("Before", m_Before),
    PL_MEMBER_PROPERTY("After", m_After),
  }
  PL_END_PROPERTIES;
}
PL_END_DYNAMIC_REFLECTED_TYPE;
// clang-format on

plTerrainTileEditCommand::plTerrainTileEditCommand()
{
  m_sDescription = "Terrain Edit";
}

plStatus plTerrainTileEditCommand::ApplyData(const plDataBuffer& data)
{
  plTerrainTileRegion region;
  plRawMemoryStreamReader reader(data.GetData(), data.GetCount());
  if (region.Read(reader).Failed())
    return plStatus("The terrain edit's data cannot be read.");

  // a tile that is not loaded (its document was reopened) has nothing to change
  if (!plTerrainTileStore::GetSingleton()->ApplyRegion(m_Component, region))
    plLog::Warning("Terrain edit skipped: its heightfield is not being edited");

  return plStatus(PL_SUCCESS);
}

plStatus plTerrainTileEditCommand::DoInternal(bool bRedo)
{
  // the first Do comes from the stroke, which changed the tile already
  if (!bRedo)
    return plStatus(PL_SUCCESS);

  return ApplyData(m_After);
}

plStatus plTerrainTileEditCommand::UndoInternal(bool bFireEvents)
{
  PL_IGNORE_UNUSED(bFireEvents);
  return ApplyData(m_Before);
}
