#pragma once

namespace plTerrainEditing
{
  /// All sources are staged before the first replacement. On error restore
  /// sources before asking the asset system to regenerate any old outputs.
  template <class Batch>
  auto CommitTileFiles(Batch& batch)
  {
    auto result = batch.Stage();
    if (result.Failed())
      return result;

    unsigned int replaced = 0;
    for (; replaced < batch.Count(); ++replaced)
    {
      result = batch.Replace(replaced);
      if (result.Failed())
        break;
    }

    unsigned int attempted = 0;
    if (result.Succeeded())
    {
      while (attempted < batch.Count())
      {
        result = batch.Transform(attempted++);
        if (result.Failed())
          break;
      }
    }

    if (result.Failed())
    {
      while (replaced > 0)
      {
        const auto restore = batch.Restore(--replaced);
        if (restore.Failed())
          result = restore;
      }
      for (unsigned int i = 0; i < attempted; ++i)
        batch.RefreshRestored(i);
    }
    return result;
  }
} // namespace plTerrainEditing
