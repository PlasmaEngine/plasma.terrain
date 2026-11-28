#pragma once

#include <EditorPluginTerrain/EditorPluginTerrainDLL.h>
#include <Foundation/Types/Uuid.h>
#include <Foundation/Types/VariantType.h>
#include <ToolsFoundation/Command/Command.h>

/// \brief The undo step of a terrain edit on one tile: the part of the tile it changed, before and after.
///
/// A stroke over several tiles adds one of these per tile to its transaction (in a partitioned scene, to the history of
/// each tile's cell, so the stroke is one linked undo step). The stroke has already changed the tile when the command
/// is added; redo writes After into the tile store again and undo writes Before (plTerrainTileStore::ApplyRegion()),
/// both previewed in the engine process. The data is the encoding of plTerrainTileRegion.
class PL_EDITORPLUGINTERRAIN_DLL plTerrainTileEditCommand : public plCommand
{
  PL_ADD_DYNAMIC_REFLECTION(plTerrainTileEditCommand, plCommand);

public:
  plTerrainTileEditCommand();

  plUuid m_Component;
  plDataBuffer m_Before;
  plDataBuffer m_After;

private:
  virtual plStatus DoInternal(bool bRedo) override;
  virtual plStatus UndoInternal(bool bFireEvents) override;
  virtual void CleanupInternal(CommandState state) override {}
  virtual plUInt64 GetRetainedBytesInternal() const override { return m_Before.GetCount() + m_After.GetCount(); }

  plStatus ApplyData(const plDataBuffer& data);
};
