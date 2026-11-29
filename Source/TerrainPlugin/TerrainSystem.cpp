#include <TerrainPlugin/TerrainPluginPCH.h>

#include <Core/World/World.h>
#include <Foundation/Algorithm/HashStream.h>
#include <Foundation/Algorithm/HashingUtils.h>
#include <Foundation/Configuration/Startup.h>
#include <Foundation/Math/Float16.h>
#include <GameEngine/Utils/ImageDataResource.h>
#include <RendererCore/Lights/Implementation/VirtualShadowPool.h>
#include <RendererCore/Material/MaterialResource.h>
#include <RendererCore/RenderContext/BindGroupBuilder.h>
#include <RendererCore/RenderContext/RenderContext.h>
#include <RendererCore/Textures/Texture2DResource.h>
#include <RendererFoundation/Device/Device.h>
#include <RendererFoundation/Resources/Buffer.h>
#include <RendererFoundation/Resources/ReadbackHelper.h>
#include <RendererFoundation/Resources/Texture.h>
#include <Shaders/Terrain/Generation/HeightfieldBakeConstants.h>
#include <Shaders/Terrain/Generation/VoxelBakeConstants.h>
#include <Shaders/Terrain/Rendering/TerrainPublishConstants.h>
#include <TerrainPlugin/Components/TerrainBrushBaseComponent.h>
#include <TerrainPlugin/TerrainSystem.h>
#include <Texture/Image/ImageUtils.h>

// clang-format off
PL_IMPLEMENT_WORLD_MODULE(plTerrainSystem);

PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plTerrainSystem, 1, plRTTINoAllocator)
PL_END_DYNAMIC_REFLECTED_TYPE;

PL_BEGIN_STATIC_REFLECTED_ENUM(plTerrainResolution, 1)
  PL_ENUM_CONSTANT(plTerrainResolution::Res32),
  PL_ENUM_CONSTANT(plTerrainResolution::Res64),
  PL_ENUM_CONSTANT(plTerrainResolution::Res128),
  PL_ENUM_CONSTANT(plTerrainResolution::Res256),
  PL_ENUM_CONSTANT(plTerrainResolution::Res512),
PL_END_STATIC_REFLECTED_ENUM;

PL_BEGIN_SUBSYSTEM_DECLARATION(TerrainPlugin, TerrainPublish)
  BEGIN_SUBSYSTEM_DEPENDENCIES
    "Foundation",
    "Core"
  END_SUBSYSTEM_DEPENDENCIES

  ON_HIGHLEVELSYSTEMS_STARTUP
  {
    plRenderWorld::GetRenderEvent().AddEventHandler(&plTerrainSystem::OnRenderEvent);
    plRenderWorld::GetFrameBindingEvent().AddEventHandler(&plTerrainSystem::OnFrameBindingEvent);
  }

  ON_HIGHLEVELSYSTEMS_SHUTDOWN
  {
    plRenderWorld::GetFrameBindingEvent().RemoveEventHandler(&plTerrainSystem::OnFrameBindingEvent);
    plRenderWorld::GetRenderEvent().RemoveEventHandler(&plTerrainSystem::OnRenderEvent);
    plTerrainSystem::OnPluginShutdown();
  }
PL_END_SUBSYSTEM_DECLARATION;
// clang-format on

plDeque<plTerrainSystem*> plTerrainSystem::s_TerrainSystems;

namespace
{
  /// Guards s_TerrainSystems. Worlds create and destroy their terrain system during the world update, which runs on
  /// the update task while the main thread renders (pipelined rendering); BeginRender walks the list on the main thread.
  plMutex s_TerrainSystemsMutex;

  /// What OnFrameBindingEvent binds for one world: the handles a terrain system published at BeginRender.
  struct plTerrainFrameBindings
  {
    plUInt32 m_uiWorldIndex = 0;
    plGALTextureHandle m_hTable;
    plGALTextureHandle m_hAtlas;
    plGALTextureHandle m_hLayerTable;
    plGALTextureHandle m_hLayerBase;
    plGALTextureHandle m_hLayerNormal;
    plGALTextureHandle m_hLayerORM;
  };

  /// Written at BeginRender on the main thread, read by the recording threads; guarded by s_FrameBindingsMutex so a
  /// recording that straddles into the next frame never reads it half written.
  plMutex s_FrameBindingsMutex;
  plHybridArray<plTerrainFrameBindings, 4> s_FrameBindings;

  /// A one-row table that reads as "no heightfields", bound for worlds without terrain. Created on the main thread at
  /// BeginRender; the recording threads only read the handle (under s_FrameBindingsMutex).
  plGALTextureHandle s_hEmptyTerrainTable;

  constexpr const char* s_szTerrainBindings[] = {"TerrainTable", "TerrainAtlas", "TerrainLayerTable", "TerrainLayerBase", "TerrainLayerNormal", "TerrainLayerORM"};

  plGALTextureHandle GetEmptyTerrainTable()
  {
    if (s_hEmptyTerrainTable.IsInvalidated() && plGALDevice::HasDefaultDevice())
    {
      plVec4 texels[TERRAIN_TABLE_ROWS];
      plMemoryUtils::ZeroFill(texels, TERRAIN_TABLE_ROWS);

      plGALTextureCreationDescription desc;
      desc.m_uiWidth = TERRAIN_TABLE_ROWS;
      desc.m_uiHeight = 1;
      desc.m_Type = plGALTextureType::Texture2D;
      desc.m_Format = plGALResourceFormat::RGBAFloat;
      desc.m_bAllowShaderResourceView = true;

      plGALSystemMemoryDescription initialData;
      initialData.m_pData = plConstByteBlobPtr(reinterpret_cast<const plUInt8*>(texels), sizeof(texels));
      initialData.m_uiRowPitch = sizeof(texels);
      initialData.m_uiSlicePitch = sizeof(texels);

      const plGALTextureHandle hTable = plGALDevice::GetDefaultDevice()->CreateTexture(desc, plArrayPtr<plGALSystemMemoryDescription>(&initialData, 1));

      PL_LOCK(s_FrameBindingsMutex);
      s_hEmptyTerrainTable = hTable;
    }

    return s_hEmptyTerrainTable;
  }
} // namespace

plTerrainSystem::plTerrainSystem(plWorld* pWorld)
  : SUPER(pWorld)
{
}

plTerrainSystem::~plTerrainSystem() = default;

void plTerrainSystem::Initialize()
{
  SUPER::Initialize();

  m_hTerrainBakeStep1Shader = plResourceManager::LoadResource<plShaderResource>("Shaders/Terrain/Generation/HeightfieldTerrainBakeStep1CS.plShader");
  m_hTerrainBakeStep2Shader = plResourceManager::LoadResource<plShaderResource>("Shaders/Terrain/Generation/HeightfieldTerrainBakeStep2CS.plShader");
  m_hTerrainPublishShader = plResourceManager::LoadResource<plShaderResource>("Shaders/Terrain/Generation/TerrainPublishCS.plShader");
  m_hVoxelBakeShader = plResourceManager::LoadResource<plShaderResource>("Shaders/Terrain/Generation/VoxelBakeCS.plShader");
  m_hVoxelMeshClearShader = plResourceManager::LoadResource<plShaderResource>("Shaders/Terrain/Generation/VoxelMeshClearCS.plShader");
  m_hVoxelSurfaceNetsPass1Shader = plResourceManager::LoadResource<plShaderResource>("Shaders/Terrain/Generation/VoxelSurfaceNetsPass1CS.plShader");
  m_hVoxelSurfaceNetsPass2Shader = plResourceManager::LoadResource<plShaderResource>("Shaders/Terrain/Generation/VoxelSurfaceNetsPass2CS.plShader");
  m_hVoxelBlurDistShader = plResourceManager::LoadResource<plShaderResource>("Shaders/Terrain/Generation/VoxelBlurDistCS.plShader");
  m_hVoxelCleanupShader = plResourceManager::LoadResource<plShaderResource>("Shaders/Terrain/Generation/VoxelCleanupCS.plShader");
  m_hVoxelFillDrawArgsShader = plResourceManager::LoadResource<plShaderResource>("Shaders/Terrain/Generation/VoxelFillDrawArgsCS.plShader");

  PL_LOCK(s_TerrainSystemsMutex);
  s_TerrainSystems.PushBack(this);
}

void plTerrainSystem::Deinitialize()
{
  // out of the list first: once removed, BeginRender no longer updates or publishes this system
  {
    PL_LOCK(s_TerrainSystemsMutex);
    s_TerrainSystems.RemoveAndSwap(this);
  }

  // and out of the bindings, before its textures go
  {
    PL_LOCK(s_FrameBindingsMutex);
    for (plUInt32 i = s_FrameBindings.GetCount(); i-- > 0;)
    {
      if (s_FrameBindings[i].m_uiWorldIndex == GetWorld()->GetIndex())
        s_FrameBindings.RemoveAtAndSwap(i);
    }
  }

  FrameCleanup();
  DestroyPublishedResources();

  plGALDevice* pDevice = plGALDevice::GetDefaultDevice();
  for (auto& patch : m_Patches)
  {
    if (!patch.m_hBakedHeights.IsInvalidated())
    {
      pDevice->DestroyBuffer(patch.m_hBakedHeights);
    }

    if (!patch.m_hBakedNormals.IsInvalidated())
    {
      pDevice->DestroyBuffer(patch.m_hBakedNormals);
    }

    if (!patch.m_hBakedMask.IsInvalidated())
    {
      pDevice->DestroyBuffer(patch.m_hBakedMask);
    }
  }
  m_Patches.Clear();

  for (auto& vol : m_VoxelVolumes)
  {
    if (!vol.m_hBakedVoxels.IsInvalidated())
      pDevice->DestroyBuffer(vol.m_hBakedVoxels);
    if (!vol.m_hBakedVoxelDist.IsInvalidated())
      pDevice->DestroyBuffer(vol.m_hBakedVoxelDist);
    if (!vol.m_hBakedVoxelDistScratch.IsInvalidated())
      pDevice->DestroyBuffer(vol.m_hBakedVoxelDistScratch);
    if (!vol.m_hGpuMeshVertices.IsInvalidated())
      pDevice->DestroyBuffer(vol.m_hGpuMeshVertices);
    if (!vol.m_hGpuMeshIndices.IsInvalidated())
      pDevice->DestroyBuffer(vol.m_hGpuMeshIndices);
    if (!vol.m_hGpuMeshCounts.IsInvalidated())
      pDevice->DestroyBuffer(vol.m_hGpuMeshCounts);
    if (!vol.m_hGpuMeshDrawArgs.IsInvalidated())
      pDevice->DestroyBuffer(vol.m_hGpuMeshDrawArgs);
    PL_DEFAULT_DELETE(vol.m_pMeshVertexReadback);
    PL_DEFAULT_DELETE(vol.m_pMeshIndexReadback);
    PL_DEFAULT_DELETE(vol.m_pMeshCountReadback);
  }
  m_VoxelVolumes.Clear();

  SUPER::Deinitialize();
}


plUInt32 plTerrainSystem::CreateHeightfield(plUInt32 uiCellsPerSide)
{
  PL_PROFILE_SCOPE("CreateHeightfield");

  // Find a free slot first
  plUInt32 uiIndex = plInvalidIndex;
  for (plUInt32 i = 0; i < m_Patches.GetCount(); ++i)
  {
    if (!m_Patches[i].m_bInUse)
    {
      uiIndex = i;
      break;
    }
  }

  if (uiIndex == plInvalidIndex)
  {
    uiIndex = m_Patches.GetCount();
    m_Patches.ExpandAndGetRef();
  }

  plTerrainData_Heightfield& patch = m_Patches[uiIndex];
  patch.m_uiCellsPerSide = uiCellsPerSide;
  patch.m_Source = plTerrainTileData();
  patch.m_bSourceOverride = false;
  patch.m_uiSourceKey = 0;
  patch.m_BorderNeighbours.Clear();
  patch.m_bInUse = true;
  patch.m_bDirty = true;
  patch.m_bPublishDirty = true;
  m_bPublishedTableDirty = true;

  // Stored grid = render vertices (CellsPerSide+1) plus 4 extra rings on each side.
  // Extra rings let normals CS use correct central-differences at patch edges,
  // and provide enough padding for Jolt's required multiple-of-4 vertex count.
  const plUInt32 uiStoredSize = uiCellsPerSide + 9;
  // Material mask starts all-zero; brushes paint into it, NormalsCS fills the rest with the default material.
  patch.m_MaskData.SetCount(uiStoredSize * uiStoredSize, 0ull);

  // Create persistent GPU buffer (UAV for CS, SRV in VS)
  plGALBufferCreationDescription bufDesc;
  bufDesc.m_uiStructSize = sizeof(float);
  bufDesc.m_uiTotalSize = uiStoredSize * uiStoredSize * sizeof(float);
  bufDesc.m_BufferFlags = plGALBufferUsageFlags::StructuredBuffer | plGALBufferUsageFlags::ShaderResource | plGALBufferUsageFlags::UnorderedAccess;
  bufDesc.m_ResourceAccess.m_bImmutable = false;

  patch.m_hBakedHeights = plGALDevice::GetDefaultDevice()->CreateBuffer(bufDesc);

  // Create persistent normal buffer (uint per vertex: XY as packed 16-bit floats)
  plGALBufferCreationDescription normDesc;
  normDesc.m_uiStructSize = sizeof(plUInt32);
  normDesc.m_uiTotalSize = uiStoredSize * uiStoredSize * sizeof(plUInt32);
  normDesc.m_BufferFlags = plGALBufferUsageFlags::StructuredBuffer | plGALBufferUsageFlags::ShaderResource | plGALBufferUsageFlags::UnorderedAccess;
  normDesc.m_ResourceAccess.m_bImmutable = false;

  patch.m_hBakedNormals = plGALDevice::GetDefaultDevice()->CreateBuffer(normDesc);

  // Create persistent material mask buffer (uint2 per vertex: 3 indices + 3 weights packed into 8 bytes)
  plGALBufferCreationDescription maskDesc;
  maskDesc.m_uiStructSize = sizeof(plUInt64);
  maskDesc.m_uiTotalSize = uiStoredSize * uiStoredSize * sizeof(plUInt64);
  maskDesc.m_BufferFlags = plGALBufferUsageFlags::StructuredBuffer | plGALBufferUsageFlags::ShaderResource | plGALBufferUsageFlags::UnorderedAccess;
  maskDesc.m_ResourceAccess.m_bImmutable = false;

  patch.m_hBakedMask = plGALDevice::GetDefaultDevice()->CreateBuffer(maskDesc);

  patch.m_pHeightReadback = PL_DEFAULT_NEW(plGALReadbackBufferHelper);
  patch.m_pMaskReadback = PL_DEFAULT_NEW(plGALReadbackBufferHelper);

  return uiIndex;
}

void plTerrainSystem::RemoveHeightfield(plUInt32& uiIdx)
{
  PL_LOCK(m_Mutex);
  m_QueuedHeightfieldsToDelete.PushBack(uiIdx);
}

void plTerrainSystem::InternalRemoveHeightfield(plUInt32& uiIdx)
{
  if (uiIdx == plInvalidIndex)
    return;

  auto& data = m_Patches[uiIdx];
  uiIdx = plInvalidIndex;

  // the patches around it read their border rings from it; they fall back to their own edge now
  for (plUInt32 uiNeighbour : data.m_BorderNeighbours)
  {
    if (uiNeighbour < m_Patches.GetCount() && m_Patches[uiNeighbour].m_bInUse)
      m_Patches[uiNeighbour].m_bDirty = true;
  }

  data.m_BorderNeighbours.Clear();
  data.m_Source = plTerrainTileData();
  data.m_bSourceOverride = false;
  data.m_uiSourceKey = 0;

  if (!data.m_hBakedHeights.IsInvalidated())
  {
    plGALDevice::GetDefaultDevice()->DestroyBuffer(data.m_hBakedHeights);
    data.m_hBakedHeights.Invalidate();
  }

  if (!data.m_hBakedNormals.IsInvalidated())
  {
    plGALDevice::GetDefaultDevice()->DestroyBuffer(data.m_hBakedNormals);
    data.m_hBakedNormals.Invalidate();
  }

  if (!data.m_hBakedMask.IsInvalidated())
  {
    plGALDevice::GetDefaultDevice()->DestroyBuffer(data.m_hBakedMask);
    data.m_hBakedMask.Invalidate();
  }

  data.m_MaskData.Clear();
  data.m_CpuBakedHeights.Clear();
  data.m_CpuDominantMaterialIndices.Clear();

  PL_DEFAULT_DELETE(data.m_pHeightReadback);
  PL_DEFAULT_DELETE(data.m_pMaskReadback);

  data.m_bInUse = false;
  data.m_bPublishDirty = true;
  data.m_hMaterial.Invalidate();
  m_bPublishedTableDirty = true;
  data.m_bNeedsColliderReadback = false;
  data.m_bReadbackPending = false;
  data.m_bColliderDataReady = false;
  data.m_bColliderUpToDate = false;
}

plTerrainData_Heightfield& plTerrainSystem::ModifyHeightfield(plUInt32 uiIdx)
{
  m_bHeightfieldsDirty = true;

  auto& data = m_Patches[uiIdx];
  data.m_bDirty = true;
  return data;
}

void plTerrainSystem::SetHeightfieldMaterial(plUInt32 uiIdx, const plMaterialResourceHandle& hMaterial)
{
  m_Patches[uiIdx].m_hMaterial = hMaterial;
}

void plTerrainSystem::OnFrameBindingEvent(const plRenderWorldFrameBindingEvent& e)
{
  plRenderContext* pContext = e.m_pRenderContext;
  if (pContext == nullptr)
    return;

  plTerrainFrameBindings bindings;
  bool bFound = false;
  plGALTextureHandle hEmptyTable;
  {
    PL_LOCK(s_FrameBindingsMutex);
    for (const plTerrainFrameBindings& entry : s_FrameBindings)
    {
      if (entry.m_uiWorldIndex == e.m_uiWorldIndex)
      {
        bindings = entry;
        bFound = true;
        break;
      }
    }
    hEmptyTable = s_hEmptyTerrainTable;
  }

  // PublishTerrain uploads the table in the same BeginRender that creates it, so a recorded table has content.
  if (bFound)
  {
    pContext->SetFrameTexture("TerrainTable", bindings.m_hTable);
    pContext->SetFrameTexture("TerrainAtlas", bindings.m_hAtlas);
    pContext->SetFrameTexture("TerrainLayerTable", bindings.m_hLayerTable);
    pContext->SetFrameTexture("TerrainLayerBase", bindings.m_hLayerBase);
    pContext->SetFrameTexture("TerrainLayerNormal", bindings.m_hLayerNormal);
    pContext->SetFrameTexture("TerrainLayerORM", bindings.m_hLayerORM);
    return;
  }

  // Frame bindings persist on the context, so a world without terrain must replace the last world's data.
  for (const char* szName : s_szTerrainBindings)
    pContext->SetFrameTexture(plTempHashedString(plStringView(szName)), plGALTextureHandle());

  pContext->SetFrameTexture("TerrainTable", hEmptyTable);
}

void plTerrainSystem::OnPluginShutdown()
{
  PL_LOCK(s_FrameBindingsMutex);
  s_FrameBindings.Clear();

  if (!s_hEmptyTerrainTable.IsInvalidated())
  {
    if (plGALDevice* pDevice = plGALDevice::GetDefaultDevice())
      pDevice->DestroyTexture(s_hEmptyTerrainTable);

    s_hEmptyTerrainTable.Invalidate();
  }
}

void plTerrainSystem::DestroyPublishedResources()
{
  plGALDevice* pDevice = plGALDevice::GetDefaultDevice();

  for (plGALTextureHandle* pTexture : {&m_hPublishedAtlas, &m_hPublishedTable, &m_hPublishedLayerTable})
  {
    if (!pTexture->IsInvalidated())
    {
      pDevice->DestroyTexture(*pTexture);
      pTexture->Invalidate();
    }
  }

  m_hPublishedLayerBase.Invalidate();
  m_hPublishedLayerNormal.Invalidate();
  m_hPublishedLayerORM.Invalidate();
  m_hPublishedMaterial.Invalidate();
  m_uiPublishedMaterialChangeCounter = plInvalidIndex;
  m_uiPublishedLayerFlags = 0;
  m_uiPublishedAtlasSize = 0;
  m_uiPublishedSlices = 0;
  m_bPublishedTableDirty = true;

  for (auto& patch : m_Patches)
    patch.m_bPublishDirty = true;
}

void plTerrainSystem::PublishTerrain()
{
  plUInt32 uiAtlasSize = 0;
  const plTerrainData_Heightfield* pMaterialPatch = nullptr;

  for (const auto& patch : m_Patches)
  {
    if (!patch.m_bInUse)
      continue;

    uiAtlasSize = plMath::Max(uiAtlasSize, patch.m_uiCellsPerSide + 1);

    if (pMaterialPatch == nullptr && patch.m_hMaterial.IsValid())
      pMaterialPatch = &patch;
  }

  if (uiAtlasSize == 0)
  {
    if (!m_hPublishedTable.IsInvalidated())
      DestroyPublishedResources();
    return;
  }

  plGALDevice* pDevice = plGALDevice::GetDefaultDevice();

  // One slice per heightfield slot, so a slot keeps its slice while others come and go.
  const plUInt32 uiSlices = plMath::Max(4u, (m_Patches.GetCount() + 3u) & ~3u);
  if (m_hPublishedAtlas.IsInvalidated() || uiAtlasSize > m_uiPublishedAtlasSize || uiSlices > m_uiPublishedSlices)
  {
    DestroyPublishedResources();

    plGALTextureCreationDescription atlasDesc;
    atlasDesc.m_uiWidth = uiAtlasSize;
    atlasDesc.m_uiHeight = uiAtlasSize;
    atlasDesc.m_uiArraySize = uiSlices;
    atlasDesc.m_Type = plGALTextureType::Texture2DArray;
    atlasDesc.m_Format = plGALResourceFormat::RGBAFloat;
    atlasDesc.m_bAllowShaderResourceView = true;
    atlasDesc.m_bAllowUAV = true;
    atlasDesc.m_ResourceAccess.m_bImmutable = false;
    m_hPublishedAtlas = pDevice->CreateTexture(atlasDesc);
    pDevice->GetTexture(m_hPublishedAtlas)->SetDebugName("TerrainAtlas");

    plGALTextureCreationDescription tableDesc;
    tableDesc.m_uiWidth = TERRAIN_TABLE_ROWS;
    tableDesc.m_uiHeight = 1 + uiSlices;
    tableDesc.m_Type = plGALTextureType::Texture2D;
    tableDesc.m_Format = plGALResourceFormat::RGBAFloat;
    tableDesc.m_bAllowShaderResourceView = true;
    tableDesc.m_ResourceAccess.m_bImmutable = false;
    m_hPublishedTable = pDevice->CreateTexture(tableDesc);
    pDevice->GetTexture(m_hPublishedTable)->SetDebugName("TerrainTable");

    plGALTextureCreationDescription layerDesc = tableDesc;
    layerDesc.m_uiWidth = TERRAIN_MAX_LAYERS;
    layerDesc.m_uiHeight = 1;
    m_hPublishedLayerTable = pDevice->CreateTexture(layerDesc);
    pDevice->GetTexture(m_hPublishedLayerTable)->SetDebugName("TerrainLayerTable");

    m_uiPublishedAtlasSize = uiAtlasSize;
    m_uiPublishedSlices = uiSlices;
  }

  const plMaterialResourceHandle hMaterial = pMaterialPatch != nullptr ? pMaterialPatch->m_hMaterial : plMaterialResourceHandle();
  bool bLayersDirty = hMaterial != m_hPublishedMaterial;

  // The layer textures are looked up every frame: streaming swaps their GPU textures as mips arrive.
  m_hPublishedLayerBase.Invalidate();
  m_hPublishedLayerNormal.Invalidate();
  m_hPublishedLayerORM.Invalidate();

  if (hMaterial.IsValid())
  {
    plResourceLock<plMaterialResource> pMaterial(hMaterial, plResourceAcquireMode::AllowLoadingFallback);
    if (pMaterial.GetAcquireResult() == plResourceAcquireResult::Final)
    {
      bLayersDirty |= pMaterial->GetCurrentResourceChangeCounter() != m_uiPublishedMaterialChangeCounter;

      auto getArray = [&](const char* szName) -> plGALTextureHandle {
        plTexture2DResourceHandle hTexture = pMaterial->GetTexture2DBinding(plTempHashedString(plStringView(szName)));
        if (!hTexture.IsValid())
          return {};

        plResourceLock<plTexture2DResource> pTexture(hTexture, plResourceAcquireMode::AllowLoadingFallback);
        if (pTexture.GetAcquireResult() != plResourceAcquireResult::Final)
          return {};

        return pTexture->GetGALTexture();
      };

      m_hPublishedLayerBase = getArray("LayerBaseTexture");
      m_hPublishedLayerNormal = getArray("LayerNormalTexture");
      m_hPublishedLayerORM = getArray("LayerORMTexture");
    }
    else
    {
      // Retry until the material has loaded.
      bLayersDirty = true;
    }
  }

  bool bAnyCopy = false;
  for (const auto& patch : m_Patches)
  {
    if (patch.m_bInUse && !patch.m_bDirty && patch.m_bPublishDirty)
      bAnyCopy = true;
  }

  if (!bAnyCopy && !bLayersDirty && !m_bPublishedTableDirty)
    return;

  PL_PROFILE_SCOPE("PublishTerrain");

  plRenderContext* pRenderContext = plRenderContext::GetDefaultInstance();
  const bool bPrevAsync = pRenderContext->GetAllowAsyncShaderLoading();
  pRenderContext->SetAllowAsyncShaderLoading(false);
  PL_SCOPE_EXIT(pRenderContext->SetAllowAsyncShaderLoading(bPrevAsync));

  plGALCommandEncoder* pCommandEncoder = pDevice->BeginCommands("TerrainPublish");

  if (bAnyCopy)
  {
    pRenderContext->BeginCompute("TerrainPublish");

    for (plUInt32 i = 0; i < m_Patches.GetCount(); ++i)
    {
      plTerrainData_Heightfield& patch = m_Patches[i];
      if (!patch.m_bInUse || patch.m_bDirty || !patch.m_bPublishDirty)
        continue;

      pRenderContext->BindShader(m_hTerrainPublishShader);

      TerrainPublishConstants constants;
      constants.VertexIdxPitch = patch.m_uiCellsPerSide + 9;
      constants.VertexCount = patch.m_uiCellsPerSide + 1;
      constants.Slice = i;
      pRenderContext->SetPushConstants("TerrainPublishConstants", constants);

      plBindGroupBuilder& bindGroup = pRenderContext->GetBindGroup(PL_GAL_BIND_GROUP_DRAW_CALL);
      bindGroup.BindBuffer("BakedHeights", patch.m_hBakedHeights);
      bindGroup.BindBuffer("BakedMask", patch.m_hBakedMask);
      bindGroup.BindTexture("TerrainAtlasOutput", m_hPublishedAtlas);

      const plUInt32 uiGroups = (constants.VertexCount + 15) / 16;
      pRenderContext->Dispatch(uiGroups, uiGroups, 1).AssertSuccess();

      patch.m_bPublishDirty = false;
    }

    pRenderContext->EndCompute();
    m_bPublishedTableDirty = true;
  }

  if (bLayersDirty)
  {
    PublishLayers(pCommandEncoder);
    m_hPublishedMaterial = hMaterial;
    m_bPublishedTableDirty = true;
  }

  if (m_bPublishedTableDirty)
  {
    plDynamicArray<plVec4> texels;
    texels.SetCount(TERRAIN_TABLE_ROWS * (1 + m_uiPublishedSlices), plVec4::MakeZero());

    texels[0].Set(static_cast<float>(m_Patches.GetCount()), static_cast<float>(m_uiPublishedAtlasSize), static_cast<float>(m_uiPublishedLayerFlags), m_fPublishedRoughnessBias);

    for (plUInt32 i = 0; i < m_Patches.GetCount(); ++i)
    {
      const plTerrainData_Heightfield& patch = m_Patches[i];

      // A slot that is unused or not copied yet keeps an all-zero row, which TerrainSample.h skips.
      if (!patch.m_bInUse || patch.m_bPublishDirty)
        continue;

      plVec4* pRow = &texels[TERRAIN_TABLE_ROWS * (1 + i)];

      const plMat4 mLocalToWorld = patch.m_GlobalTransform.GetAsMat4();
      const plMat4 mWorldToLocal = patch.m_GlobalTransform.GetInverse().GetAsMat4();

      for (plUInt32 r = 0; r < 3; ++r)
      {
        pRow[TERRAIN_TABLE_WORLD_TO_LOCAL + r] = mWorldToLocal.GetRow(r);
        pRow[TERRAIN_TABLE_LOCAL_TO_WORLD + r] = mLocalToWorld.GetRow(r);
      }

      pRow[TERRAIN_TABLE_PARAMS].Set(static_cast<float>(patch.m_uiCellsPerSide), patch.m_fGridSpacing, static_cast<float>(i), 1.0f);

      const float fSize = static_cast<float>(patch.m_uiCellsPerSide) * patch.m_fGridSpacing;
      plBoundingBox bounds = plBoundingBox::MakeInvalid();
      for (plUInt32 c = 0; c < 4; ++c)
        bounds.ExpandToInclude(patch.m_GlobalTransform.TransformPosition(plVec3((c & 1) ? fSize : 0.0f, (c & 2) ? fSize : 0.0f, 0.0f)));

      pRow[TERRAIN_TABLE_BOUNDS].Set(bounds.m_vMin.x, bounds.m_vMin.y, bounds.m_vMax.x, bounds.m_vMax.y);
    }

    plBoundingBoxu32 destBox;
    destBox.m_vMin.Set(0, 0, 0);
    destBox.m_vMax.Set(TERRAIN_TABLE_ROWS, 1 + m_uiPublishedSlices, 1);

    plGALSystemMemoryDescription memDesc;
    memDesc.m_uiRowPitch = TERRAIN_TABLE_ROWS * sizeof(plVec4);
    memDesc.m_pData = plMakeByteBlobPtr(texels.GetData(), texels.GetCount());

    pCommandEncoder->UpdateTexture(m_hPublishedTable, plGALTextureSubresource(), destBox, memDesc);
    m_bPublishedTableDirty = false;
  }

  pDevice->EndCommands(pCommandEncoder);
}

void plTerrainSystem::PublishLayers(plGALCommandEncoder* pCommandEncoder)
{
  plVec4 texels[TERRAIN_MAX_LAYERS];
  m_uiPublishedLayerFlags = 0;
  m_uiPublishedMaterialChangeCounter = plInvalidIndex;

  plMaterialResourceHandle hMaterial;
  for (const auto& patch : m_Patches)
  {
    if (patch.m_bInUse && patch.m_hMaterial.IsValid())
    {
      hMaterial = patch.m_hMaterial;
      break;
    }
  }

  float fTextureScale = 0.5f;
  bool bStochastic = false;
  plVec2I32 texIndices[TERRAIN_MAX_LAYERS];
  float fLayerScales[TERRAIN_MAX_LAYERS];
  for (plUInt32 i = 0; i < TERRAIN_MAX_LAYERS; ++i)
  {
    texIndices[i].SetZero();
    fLayerScales[i] = 1.0f;
  }

  if (hMaterial.IsValid())
  {
    plResourceLock<plMaterialResource> pMaterial(hMaterial, plResourceAcquireMode::AllowLoadingFallback);
    if (pMaterial.GetAcquireResult() == plResourceAcquireResult::Final)
    {
      m_uiPublishedMaterialChangeCounter = pMaterial->GetCurrentResourceChangeCounter();
      m_uiPublishedLayerFlags = TERRAIN_LAYERS_PRESENT;

      plVariant value = pMaterial->GetParameter("TextureScale");
      if (value.CanConvertTo<float>())
        fTextureScale = value.ConvertTo<float>();

      value = pMaterial->GetParameter("RoughnessBias");
      m_fPublishedRoughnessBias = value.CanConvertTo<float>() ? value.ConvertTo<float>() : 0.0f;

      value = pMaterial->GetParameter("UseStochasticSampling");
      bStochastic = value.CanConvertTo<bool>() && value.ConvertTo<bool>();
      if (bStochastic)
        m_uiPublishedLayerFlags |= TERRAIN_LAYERS_STOCHASTIC;

      plStringBuilder sName;
      for (plUInt32 i = 0; i < TERRAIN_MAX_LAYERS; ++i)
      {
        sName.SetFormat("Material{}TextureIndex", i);
        value = pMaterial->GetParameter(plTempHashedString(sName));
        if (value.CanConvertTo<plVec2I32>())
          texIndices[i] = value.ConvertTo<plVec2I32>();

        sName.SetFormat("Material{}Scale", i);
        value = pMaterial->GetParameter(plTempHashedString(sName));
        if (value.CanConvertTo<float>())
          fLayerScales[i] = value.ConvertTo<float>();
      }
    }
  }

  for (plUInt32 i = 0; i < TERRAIN_MAX_LAYERS; ++i)
    texels[i].Set(static_cast<float>(texIndices[i].x), static_cast<float>(texIndices[i].y), fTextureScale * fLayerScales[i], 0.0f);

  plBoundingBoxu32 destBox;
  destBox.m_vMin.Set(0, 0, 0);
  destBox.m_vMax.Set(TERRAIN_MAX_LAYERS, 1, 1);

  plGALSystemMemoryDescription memDesc;
  memDesc.m_uiRowPitch = sizeof(texels);
  memDesc.m_pData = plMakeByteBlobPtr(texels, TERRAIN_MAX_LAYERS);

  pCommandEncoder->UpdateTexture(m_hPublishedLayerTable, plGALTextureSubresource(), destBox, memDesc);
}

plGALBufferHandle plTerrainSystem::GetHeightBuffer(plUInt32 uiPatchIndex) const
{
  if (uiPatchIndex < m_Patches.GetCount() && m_Patches[uiPatchIndex].m_bInUse)
    return m_Patches[uiPatchIndex].m_hBakedHeights;

  return plGALBufferHandle();
}

plGALBufferHandle plTerrainSystem::GetNormalBuffer(plUInt32 uiPatchIndex) const
{
  if (uiPatchIndex < m_Patches.GetCount() && m_Patches[uiPatchIndex].m_bInUse)
    return m_Patches[uiPatchIndex].m_hBakedNormals;

  return plGALBufferHandle();
}

plGALBufferHandle plTerrainSystem::GetMaskBuffer(plUInt32 uiPatchIndex) const
{
  if (uiPatchIndex < m_Patches.GetCount() && m_Patches[uiPatchIndex].m_bInUse)
    return m_Patches[uiPatchIndex].m_hBakedMask;

  return plGALBufferHandle();
}

plUInt32 plTerrainSystem::GetCellsPerSide(plUInt32 uiPatchIndex) const
{
  return (uiPatchIndex < m_Patches.GetCount()) ? m_Patches[uiPatchIndex].m_uiCellsPerSide : 128;
}

void plTerrainSystem::SetSourceOverride(plUInt32 uiPatchIndex, const plTerrainTileData& source)
{
  auto& patch = ModifyHeightfield(uiPatchIndex);
  PL_ASSERT_DEV(source.GetCellsPerSide() == patch.m_uiCellsPerSide, "Source override has {} cells per side, the patch {}", source.GetCellsPerSide(), patch.m_uiCellsPerSide);

  patch.m_Source = source;
  patch.m_bSourceOverride = true;
}

plTerrainTileData& plTerrainSystem::ModifySourceOverride(plUInt32 uiPatchIndex)
{
  auto& patch = ModifyHeightfield(uiPatchIndex);

  if (!patch.m_bSourceOverride && patch.m_Source.IsEmpty())
    ReadSourceFromImages(patch);

  patch.m_bSourceOverride = true;
  return patch.m_Source;
}

void plTerrainSystem::ClearSourceOverride(plUInt32 uiPatchIndex)
{
  if (uiPatchIndex >= m_Patches.GetCount() || !m_Patches[uiPatchIndex].m_bSourceOverride)
    return;

  ModifyHeightfield(uiPatchIndex).m_bSourceOverride = false;
}

bool plTerrainSystem::HasSourceOverride(plUInt32 uiPatchIndex) const
{
  return uiPatchIndex < m_Patches.GetCount() && m_Patches[uiPatchIndex].m_bSourceOverride;
}

const plTerrainTileData& plTerrainSystem::GetSource(plUInt32 uiPatchIndex)
{
  auto& patch = m_Patches[uiPatchIndex];

  if (patch.m_Source.IsEmpty())
    ReadSourceFromImages(patch);

  return patch.m_Source;
}

void plTerrainSystem::ReadSourceFromImages(plTerrainData_Heightfield& ref_patch)
{
  ref_patch.m_Source.Reset(ref_patch.m_uiCellsPerSide);

  if (ref_patch.m_hHeightImage.IsValid() && ref_patch.m_fHeightScale > 0.0f)
  {
    plResourceLock<plImageDataResource> imgLock(ref_patch.m_hHeightImage, plResourceAcquireMode::BlockTillLoaded_NeverFail);
    if (imgLock.GetAcquireResult() == plResourceAcquireResult::Final)
      ref_patch.m_Source.ReadHeights(imgLock->GetDescriptor().m_Image, ref_patch.m_vImageOffset, ref_patch.m_vImageSize, ref_patch.m_fHeightScale);
  }

  if (ref_patch.m_hLayerImage.IsValid())
  {
    plResourceLock<plImageDataResource> imgLock(ref_patch.m_hLayerImage, plResourceAcquireMode::BlockTillLoaded_NeverFail);
    if (imgLock.GetAcquireResult() == plResourceAcquireResult::Final)
      ref_patch.m_Source.ReadLayers(imgLock->GetDescriptor().m_Image, ref_patch.m_vImageOffset, ref_patch.m_vImageSize);
  }
}

void plTerrainSystem::FindNeighbours(plUInt32 uiPatchIndex, plTerrainTileNeighbours& out_neighbours, plUInt32* out_pIndices)
{
  out_neighbours = plTerrainTileNeighbours();

  if (out_pIndices != nullptr)
  {
    for (plUInt32 i = 0; i < 9; ++i)
      out_pIndices[i] = plInvalidIndex;
  }

  const auto& self = m_Patches[uiPatchIndex];
  out_neighbours.m_pTiles[1][1] = &GetSource(uiPatchIndex);

  const float fPatchSize = self.m_fGridSpacing * static_cast<float>(self.m_uiCellsPerSide);
  if (fPatchSize <= 0.0f)
    return;

  const plTransform invSelf = self.m_GlobalTransform.GetInverse();
  // a neighbour is off its grid position by less than a hundredth of a cell
  const float fTolerance = 0.01f / static_cast<float>(self.m_uiCellsPerSide);

  for (plUInt32 j = 0; j < m_Patches.GetCount(); ++j)
  {
    const auto& other = m_Patches[j];
    if (j == uiPatchIndex || !other.m_bInUse || other.m_uiCellsPerSide != self.m_uiCellsPerSide)
      continue;

    if (!plMath::IsEqual(other.m_fGridSpacing, self.m_fGridSpacing, self.m_fGridSpacing * 0.001f))
      continue;

    if (!other.m_GlobalTransform.m_qRotation.IsEqualRotation(self.m_GlobalTransform.m_qRotation, 0.0001f) ||
        !other.m_GlobalTransform.m_vScale.IsEqual(self.m_GlobalTransform.m_vScale, 0.0001f))
      continue;

    // the other patch's origin in this patch's space, in patch sizes
    const plVec3 vLocal = invSelf.TransformPosition(other.m_GlobalTransform.m_vPosition);
    const float fX = vLocal.x / fPatchSize;
    const float fY = vLocal.y / fPatchSize;
    const float fRoundX = plMath::Round(fX);
    const float fRoundY = plMath::Round(fY);

    if (plMath::Abs(fX - fRoundX) > fTolerance || plMath::Abs(fY - fRoundY) > fTolerance)
      continue;

    const plInt32 dx = static_cast<plInt32>(fRoundX);
    const plInt32 dy = static_cast<plInt32>(fRoundY);
    if ((dx == 0 && dy == 0) || plMath::Abs(dx) > 1 || plMath::Abs(dy) > 1)
      continue;

    out_neighbours.m_pTiles[dy + 1][dx + 1] = &GetSource(j);
    out_neighbours.m_fHeightOffset[dy + 1][dx + 1] = vLocal.z;

    if (out_pIndices != nullptr)
      out_pIndices[(dy + 1) * 3 + (dx + 1)] = j;
  }
}

void plTerrainSystem::RefreshSources()
{
  for (plUInt32 i = 0; i < m_Patches.GetCount(); ++i)
  {
    auto& patch = m_Patches[i];
    if (!patch.m_bInUse || !patch.m_bDirty)
      continue;

    if (!patch.m_bSourceOverride)
      ReadSourceFromImages(patch);

    plUInt64 uiKey = patch.m_Source.ComputeHash();
    uiKey = plHashingUtils::xxHash64(&patch.m_GlobalTransform, sizeof(plTransform), uiKey);
    uiKey = plHashingUtils::xxHash64(&patch.m_fGridSpacing, sizeof(float), uiKey);

    if (uiKey == patch.m_uiSourceKey)
      continue;

    patch.m_uiSourceKey = uiKey;

    // the neighbours it had and the ones it has now read their border rings from it
    for (plUInt32 uiNeighbour : patch.m_BorderNeighbours)
    {
      if (uiNeighbour < m_Patches.GetCount() && m_Patches[uiNeighbour].m_bInUse)
        m_Patches[uiNeighbour].m_bDirty = true;
    }

    plTerrainTileNeighbours neighbours;
    plUInt32 indices[9];
    FindNeighbours(i, neighbours, indices);

    for (plUInt32 uiNeighbour : indices)
    {
      if (uiNeighbour != plInvalidIndex)
        m_Patches[uiNeighbour].m_bDirty = true;
    }
  }
}

plUInt32 plTerrainSystem::CreatePointBrush()
{
  for (plUInt32 idx = 0; idx < m_PointBrushes.GetCount(); ++idx)
  {
    if (!m_PointBrushes[idx].m_bInUse)
    {
      m_PointBrushes[idx].m_bInUse = true;
      return idx;
    }
  }

  m_PointBrushes.ExpandAndGetRef().m_bInUse = true;
  return m_PointBrushes.GetCount() - 1;
}

void plTerrainSystem::RemovePointBrush(plUInt32& uiIdx)
{
  if (uiIdx == plInvalidIndex)
    return;

  PL_ASSERT_DEV(uiIdx < m_PointBrushes.GetCount(), "Invalid brush index");

  m_bPointBrushesDirty = true;
  m_PointBrushes[uiIdx].m_bInUse = false;
  uiIdx = plInvalidIndex;
}

const plTerrainData_PointBrush& plTerrainSystem::ReadPointBrush(plUInt32 uiIdx) const
{
  return m_PointBrushes[uiIdx];
}

plTerrainData_PointBrush& plTerrainSystem::ModifyPointBrush(plUInt32 uiIdx)
{
  m_bPointBrushesDirty = true;
  return m_PointBrushes[uiIdx];
}

void plTerrainSystem::OnRenderEvent(const plRenderWorldRenderEvent& e)
{
  if (e.m_Type != plRenderWorldRenderEvent::Type::BeginRender)
    return;

  // the lock is held through the updates: a world update on the update task cannot remove a system while it is published
  plHybridArray<plTerrainFrameBindings, 4> bindings;
  ForEachTerrainSystem([&](plTerrainSystem& ref_terrain)
    {
      ref_terrain.UpdateTerrain();
      ref_terrain.PublishTerrain();

      if (ref_terrain.m_hPublishedTable.IsInvalidated())
        return;

      plTerrainFrameBindings& entry = bindings.ExpandAndGetRef();
      entry.m_uiWorldIndex = ref_terrain.GetWorld()->GetIndex();
      entry.m_hTable = ref_terrain.m_hPublishedTable;
      entry.m_hAtlas = ref_terrain.m_hPublishedAtlas;
      entry.m_hLayerTable = ref_terrain.m_hPublishedLayerTable;
      entry.m_hLayerBase = ref_terrain.m_hPublishedLayerBase;
      entry.m_hLayerNormal = ref_terrain.m_hPublishedLayerNormal;
      entry.m_hLayerORM = ref_terrain.m_hPublishedLayerORM;
    });

  // GAL resources are created here on the main thread, not lazily on a recording thread
  GetEmptyTerrainTable();

  PL_LOCK(s_FrameBindingsMutex);
  s_FrameBindings = bindings;
}

void plTerrainSystem::ForEachTerrainSystem(const plDelegate<void(plTerrainSystem&)>& func)
{
  PL_LOCK(s_TerrainSystemsMutex);

  for (plTerrainSystem* pTerrain : s_TerrainSystems)
    func(*pTerrain);
}

void plTerrainSystem::UpdateTerrain()
{
  FrameCleanup();
  ProcessPendingHeightfieldReadbacks();

  bool bAnyDirty = false;
  bool bAnyReadbackNeeded = false;
  for (const auto& patch : m_Patches)
  {
    if (!patch.m_bInUse)
      continue;

    if (patch.m_bDirty)
    {
      bAnyDirty = true;
    }

    // A readback is needed when requested, not yet in flight, data not ready, and collider not already current.
    if (patch.m_bNeedsColliderReadback && !patch.m_bReadbackPending && !patch.m_bColliderDataReady && !patch.m_bColliderUpToDate)
    {
      bAnyReadbackNeeded = true;
    }
  }

  for (const auto& vol : m_VoxelVolumes)
  {
    if (!vol.m_bInUse)
      continue;

    if (vol.m_bDirty)
      bAnyDirty = true;

    if (vol.m_bCollisionReadbackPending)
      bAnyReadbackNeeded = true;

    if (vol.m_bNeedsCollisionReadback && vol.m_bGpuMeshReady && !vol.m_bCollisionReadbackPending)
      bAnyReadbackNeeded = true;
  }

  if (!bAnyDirty && !m_bPointBrushesDirty && !bAnyReadbackNeeded)
    return;

  PL_PROFILE_SCOPE("UpdateTerrain");

  RefreshSources();

  plRenderContext* pRenderContext = plRenderContext::GetDefaultInstance();
  plGALDevice* pDevice = plGALDevice::GetDefaultDevice();

  // Don't allow async shader loading — we need the shader ready now
  const bool bPrevAsync = pRenderContext->GetAllowAsyncShaderLoading();
  pRenderContext->SetAllowAsyncShaderLoading(false);
  PL_SCOPE_EXIT(pRenderContext->SetAllowAsyncShaderLoading(bPrevAsync));

  plGALCommandEncoder* pCommandEncoder = pDevice->BeginCommands("TerrainBake");

  pRenderContext->BeginCompute("TerrainBake");

  for (plUInt32 i = 0; i < m_Patches.GetCount(); ++i)
  {
    plTerrainData_Heightfield& patch = m_Patches[i];

    if (!patch.m_bInUse)
      continue;

    bool bShouldBake = patch.m_bDirty;

    if (m_bPointBrushesDirty)
    {
      const plUInt64 uiNewHash = ComputeHeightfieldOverlapHash(patch);
      if (uiNewHash != patch.m_uiBrushOverlapHash)
        bShouldBake = true;
      patch.m_uiBrushOverlapHash = uiNewHash;
    }

    if (bShouldBake)
    {
      // Re-bake; readback is triggered inside UpdateHeightfield if needed.
      UpdateHeightfield(i, pRenderContext, pDevice, pCommandEncoder);
    }
    else if (patch.m_bNeedsColliderReadback && !patch.m_bReadbackPending && !patch.m_bColliderDataReady && !patch.m_bColliderUpToDate)
    {
      // Terrain is already clean but a collider readback was requested (e.g. collider enabled after bake).
      // Issue a standalone readback without re-baking.
      patch.m_pHeightReadback->ReadbackBuffer(*pCommandEncoder, patch.m_hBakedHeights);
      if (patch.m_pMaskReadback != nullptr)
        patch.m_pMaskReadback->ReadbackBuffer(*pCommandEncoder, patch.m_hBakedMask);
      patch.m_bReadbackPending = true;
      patch.m_bColliderDataReady = false;
    }
  }

  // Voxel volumes
  for (plUInt32 i = 0; i < m_VoxelVolumes.GetCount(); ++i)
  {
    plTerrainData_Voxel& vol = m_VoxelVolumes[i];
    if (!vol.m_bInUse)
      continue;

    bool bShouldBake = vol.m_bDirty;
    plUInt64 uiNewHash = vol.m_uiBrushOverlapHash;
    if (m_bPointBrushesDirty)
    {
      uiNewHash = ComputeVoxelOverlapHash(vol);
      if (uiNewHash != vol.m_uiBrushOverlapHash)
        bShouldBake = true;
    }

    if (bShouldBake)
    {
      vol.m_uiBrushOverlapHash = uiNewHash;
      UpdateVoxels(i, pRenderContext, pDevice, pCommandEncoder);
    }
    else if (vol.m_bNeedsCollisionReadback && vol.m_bGpuMeshReady && !vol.m_bCollisionReadbackPending)
    {
      // Mesh is already baked; issue a standalone collision readback (counts + verts + idxs) without re-baking.
      vol.m_pMeshCountReadback->ReadbackBuffer(*pCommandEncoder, vol.m_hGpuMeshCounts);
      vol.m_pMeshVertexReadback->ReadbackBuffer(*pCommandEncoder, vol.m_hGpuMeshVertices);
      vol.m_pMeshIndexReadback->ReadbackBuffer(*pCommandEncoder, vol.m_hGpuMeshIndices);
      vol.m_bCollisionReadbackPending = true;
    }
  }

  pRenderContext->EndCompute();
  pDevice->EndCommands(pCommandEncoder);

  ProcessPendingMeshReadbacks();
  m_bPointBrushesDirty = false;
}

plUInt64 plTerrainSystem::ComputeHeightfieldOverlapHash(const plTerrainData_Heightfield& heightfield) const
{
  const plTransform invTrans = heightfield.m_GlobalTransform.GetInverse();
  const float fSize = (float)heightfield.m_uiCellsPerSide * heightfield.m_fGridSpacing;

  plHashStreamWriter64 writer;

  for (plUInt32 i = 0; i < m_PointBrushes.GetCount(); ++i)
  {
    const auto& brush = m_PointBrushes[i];
    if (!brush.m_bInUse || !brush.m_bAffectHeightfields)
      continue;

    if (!brush.m_IncludeTags.IsEmpty() && !brush.m_IncludeTags.IsAnySet(heightfield.m_Tags))
      continue;

    const plVec3 vLocalCenter = invTrans * brush.m_vPosition;
    const float fConservativeRadius = plMath::Sqrt(brush.m_vHalfExtents.x * brush.m_vHalfExtents.x + brush.m_vHalfExtents.y * brush.m_vHalfExtents.y) + brush.m_fInnerRadius + brush.m_fOuterRadius;

    const float fClampedX = plMath::Clamp(vLocalCenter.x, 0.0f, fSize);
    const float fClampedY = plMath::Clamp(vLocalCenter.y, 0.0f, fSize);
    const float fDx = vLocalCenter.x - fClampedX;
    const float fDy = vLocalCenter.y - fClampedY;

    if (fDx * fDx + fDy * fDy > fConservativeRadius * fConservativeRadius)
      continue;

    writer << i;
    writer << brush.m_vPosition.x << brush.m_vPosition.y << brush.m_vPosition.z;
    writer << brush.m_qRotation.x << brush.m_qRotation.y << brush.m_qRotation.z << brush.m_qRotation.w;
    writer << brush.m_vHalfExtents.x << brush.m_vHalfExtents.y;
    writer << brush.m_fHalfExtentZ << brush.m_fHalfExtentYTop;
    writer << brush.m_fInnerRadius << brush.m_fOuterRadius << brush.m_fFalloff;
    writer << brush.m_eModifyMode.GetValue();
    writer << brush.m_uiMaterialIndex << brush.m_fMaterialStrength;
    writer << brush.m_fNoise;
    writer << brush.m_fNoiseScale;
    writer << brush.m_iPriority;
    brush.m_IncludeTags.Save(writer);
  }

  writer << heightfield.m_uiDefaultMaterialIndex;
  heightfield.m_Tags.Save(writer);

  return writer.GetHashValue();
}

void plTerrainSystem::FindOverlappingBrushes(const plTerrainData_Heightfield& heightfield, plDynamicArray<TerrainBrushData>& brushes) const
{
  const plTransform invTrans = heightfield.m_GlobalTransform.GetInverse();
  const float fSize = (float)heightfield.m_uiCellsPerSide * heightfield.m_fGridSpacing;

  brushes.Clear();
  brushes.Reserve(m_PointBrushes.GetCount());

  const plMat3 mInvTerrainRot = heightfield.m_GlobalTransform.m_qRotation.GetAsMat3().GetTranspose();

  for (auto& brush : m_PointBrushes)
  {
    if (!brush.m_bInUse || !brush.m_bAffectHeightfields)
      continue;

    if (!brush.m_IncludeTags.IsEmpty() && !brush.m_IncludeTags.IsAnySet(heightfield.m_Tags))
      continue;

    // Skip brushes whose conservative footprint does not overlap the heightfield XY extent.
    const plVec3 vLocalCenter = invTrans * brush.m_vPosition;
    const float fConservativeRadius = plMath::Sqrt(brush.m_vHalfExtents.x * brush.m_vHalfExtents.x + brush.m_vHalfExtents.y * brush.m_vHalfExtents.y) + brush.m_fInnerRadius + brush.m_fOuterRadius;
    const float fClampedX = plMath::Clamp(vLocalCenter.x, 0.0f, fSize);
    const float fClampedY = plMath::Clamp(vLocalCenter.y, 0.0f, fSize);
    const float fDx = vLocalCenter.x - fClampedX;
    const float fDy = vLocalCenter.y - fClampedY;
    if (fDx * fDx + fDy * fDy > fConservativeRadius * fConservativeRadius)
      continue;

    TerrainBrushData& bd = brushes.ExpandAndGetRef();
    bd.Position = vLocalCenter;
    // bd.Position.z -= 0.5f; // keep the brush component slightly above the baked terrain so its icon remains visible
    bd.HalfExtentX = brush.m_vHalfExtents.x;
    bd.HalfExtentYBottom = brush.m_vHalfExtents.y;
    bd.HalfExtentYTop = brush.m_fHalfExtentYTop;
    bd.InnerRadius = brush.m_fInnerRadius;
    bd.OuterRadius = plMath::Max(brush.m_fOuterRadius, 0.0001f);
    bd.Falloff = brush.m_fFalloff;
    bd.ModifyMode = brush.m_eModifyMode.GetValue();
    bd.MaterialIndex = brush.m_uiMaterialIndex;
    bd.MaterialStrength = brush.m_fMaterialStrength;
    bd.Noise = brush.m_fNoise;
    bd.NoiseScale = brush.m_fNoiseScale;
    bd.Priority = static_cast<float>(brush.m_iPriority);
    {
      const plUInt16 uiRawZ = plFloat16(brush.m_fHalfExtentZ).GetRawData();
      bd.HalfExtentZLow = static_cast<plUInt8>(uiRawZ & 0xFFu);
      bd.HalfExtentZHigh = static_cast<plUInt8>(uiRawZ >> 8u);
    }

    // Build the inverse rotation from terrain-local space into brush-local space.
    // mLocalBrushRot = invTerrainRot * brushWorldRot  (takes brush-local -> terrain-local)
    // mInvLocalBrushRot = transpose of above          (takes terrain-local -> brush-local)
    const plMat3 mInvLocalBrushRot = (mInvTerrainRot * brush.m_qRotation.GetAsMat3()).GetTranspose();

    bd.InvRotRow0 = mInvLocalBrushRot.GetRow(0);
    bd.InvRotRow1 = mInvLocalBrushRot.GetRow(1);
    bd.InvRotRow2 = mInvLocalBrushRot.GetRow(2);
  }

  // Primary sort: priority ascending (higher priority = applied later = wins).
  // Within the same priority: Carve last, then Max < Min < Set, then by height.
  brushes.Sort([](const TerrainBrushData& a, const TerrainBrushData& b) -> bool
    {
      if (a.Priority != b.Priority)
        return a.Priority < b.Priority;
      const bool aCarve = a.ModifyMode == plTerrainModifyMode::Carve;
      const bool bCarve = b.ModifyMode == plTerrainModifyMode::Carve;
      if (aCarve != bCarve)
        return !aCarve;
      if (a.ModifyMode != b.ModifyMode)
        return a.ModifyMode < b.ModifyMode;
      if (a.ModifyMode == 1u)             // Min: descending height
        return a.Position.z > b.Position.z;
      return a.Position.z < b.Position.z; // Max / Set / Ignore: ascending height
    });
}

plGALBufferHandle plTerrainSystem::CreateBrushBuffer(plDynamicArray<TerrainBrushData>& brushes, plGALDevice* pDevice, plGALCommandEncoder* pCommandEncoder) const
{
  // Always allocate at least one element so the binding is always valid.
  // BrushCount=0 prevents the shader from indexing into it.
  if (brushes.IsEmpty())
    brushes.ExpandAndGetRef();

  plGALBufferCreationDescription brushDesc;
  brushDesc.m_uiStructSize = sizeof(TerrainBrushData);
  brushDesc.m_uiTotalSize = brushes.GetCount() * sizeof(TerrainBrushData);
  brushDesc.m_BufferFlags = plGALBufferUsageFlags::StructuredBuffer | plGALBufferUsageFlags::ShaderResource;
  brushDesc.m_ResourceAccess.m_bImmutable = false;

  plGALBufferHandle hBrushBuffer = pDevice->CreateBuffer(brushDesc);
  pCommandEncoder->UpdateBuffer(hBrushBuffer, 0, plArrayPtr<const plUInt8>(reinterpret_cast<const plUInt8*>(brushes.GetData()), brushes.GetCount() * sizeof(TerrainBrushData)), plGALUpdateMode::AheadOfTime);

  return hBrushBuffer;
}

void plTerrainSystem::UpdateHeightfield(plUInt32 uiIndex, plRenderContext* pRenderContext, plGALDevice* pDevice, plGALCommandEncoder* pCommandEncoder)
{
  PL_PROFILE_SCOPE("UpdateHeightfield");

  auto& patch = m_Patches[uiIndex];

  // Terrain is being re-baked; any previously built collider is now stale.
  patch.m_bColliderUpToDate = false;

  plHybridArray<TerrainBrushData, 16> brushCPUData;
  FindOverlappingBrushes(patch, brushCPUData);
  const plUInt32 uiNumBrushes = brushCPUData.GetCount();

  auto hBrushBuffer = CreateBrushBuffer(brushCPUData, pDevice, pCommandEncoder);

  // The stored grid: the patch's source plus 4 rings read from the neighbouring patches (or its own edge repeated).
  const plUInt32 S = patch.m_uiCellsPerSide + 9;
  plTerrainTileNeighbours neighbours;
  plUInt32 neighbourIndices[9];
  FindNeighbours(uiIndex, neighbours, neighbourIndices);

  patch.m_BorderNeighbours.Clear();
  for (plUInt32 uiNeighbour : neighbourIndices)
  {
    if (uiNeighbour != plInvalidIndex)
      patch.m_BorderNeighbours.PushBack(uiNeighbour);
  }

  plDynamicArray<float> srcHeights;
  srcHeights.SetCountUninitialized(S * S);

  // The source mask is the painted layers when the source has any, else the CPU mask (all zero: default material).
  plDynamicArray<plUInt64> layerMask;
  plArrayPtr<const plUInt64> sourceMask = patch.m_MaskData;

  if (patch.m_Source.HasLayers())
  {
    layerMask.SetCountUninitialized(S * S);
    sourceMask = layerMask;
  }

  plTerrainBuildStoredSource(neighbours, srcHeights, layerMask);

  // Upload source heights to a transient buffer
  plGALBufferCreationDescription srcDesc;
  srcDesc.m_uiStructSize = sizeof(float);
  srcDesc.m_uiTotalSize = srcHeights.GetCount() * sizeof(float);
  srcDesc.m_BufferFlags = plGALBufferUsageFlags::StructuredBuffer | plGALBufferUsageFlags::ShaderResource;
  srcDesc.m_ResourceAccess.m_bImmutable = false;

  plGALBufferHandle hSourceBuffer = pDevice->CreateBuffer(srcDesc);

  pCommandEncoder->UpdateBuffer(hSourceBuffer, 0, plArrayPtr<const plUInt8>(reinterpret_cast<const plUInt8*>(srcHeights.GetData()), srcHeights.GetCount() * sizeof(float)),
    plGALUpdateMode::AheadOfTime);

  // Upload source material mask to a transient buffer
  plGALBufferCreationDescription srcMaskDesc;
  srcMaskDesc.m_uiStructSize = sizeof(plUInt64);
  srcMaskDesc.m_uiTotalSize = sourceMask.GetCount() * sizeof(plUInt64);
  srcMaskDesc.m_BufferFlags = plGALBufferUsageFlags::StructuredBuffer | plGALBufferUsageFlags::ShaderResource;
  srcMaskDesc.m_ResourceAccess.m_bImmutable = false;

  plGALBufferHandle hSourceMask = pDevice->CreateBuffer(srcMaskDesc);
  pCommandEncoder->UpdateBuffer(hSourceMask, 0, plArrayPtr<const plUInt8>(reinterpret_cast<const plUInt8*>(sourceMask.GetPtr()), sourceMask.GetCount() * sizeof(plUInt64)),
    plGALUpdateMode::AheadOfTime);

  // Dispatch covers the full stored grid including the 4-vertex border on each side.
  const plUInt32 uiStoredSize = patch.m_uiCellsPerSide + 9;
  const plUInt32 uiGroups = (uiStoredSize + 15) / 16;

  // Pass 1: bake heights and finalized material mask from source + brushes.
  // Mask normalization (default-material fill, sum-to-1, sort by weight desc) happens here too,
  // because there is no UAV-to-UAV barrier between consecutive dispatches on BakedMask, which previously
  // caused Pass 2 to read stale per-vertex masks from earlier bakes.
  {
    pRenderContext->BindShader(m_hTerrainBakeStep1Shader);

    HeightfieldBakeConstants constants;
    constants.GridSpacing = patch.m_fGridSpacing;
    constants.VertexIdxPitch = uiStoredSize;
    constants.BrushCount = uiNumBrushes;
    constants.DefaultMaterialIndex = patch.m_uiDefaultMaterialIndex;
    constants.PatchOriginX = patch.m_GlobalTransform.m_vPosition.x;
    constants.PatchOriginY = patch.m_GlobalTransform.m_vPosition.y;
    pRenderContext->SetPushConstants("HeightfieldBakeConstants", constants);

    plBindGroupBuilder& bindGroup = pRenderContext->GetBindGroup(PL_GAL_BIND_GROUP_DRAW_CALL);
    bindGroup.BindBuffer("SourceHeights", hSourceBuffer);
    bindGroup.BindBuffer("BakedHeights", patch.m_hBakedHeights);
    bindGroup.BindBuffer("SourceMask", hSourceMask);
    bindGroup.BindBuffer("BakedMask", patch.m_hBakedMask);
    bindGroup.BindBuffer("Brushes", hBrushBuffer);

    pRenderContext->Dispatch(uiGroups, uiGroups, 1).AssertSuccess();
  }

  // Pass 2: derive normals from BakedHeights (SRV) into BakedNormals (UAV).
  // BakedHeights binds as SRV here (was UAV in Pass 1) so the engine inserts the required barrier.
  {
    pRenderContext->BindShader(m_hTerrainBakeStep2Shader);

    HeightfieldBakeConstants constants;
    constants.GridSpacing = patch.m_fGridSpacing;
    constants.VertexIdxPitch = uiStoredSize;
    pRenderContext->SetPushConstants("HeightfieldBakeConstants", constants);

    plBindGroupBuilder& bindGroup = pRenderContext->GetBindGroup(PL_GAL_BIND_GROUP_DRAW_CALL);
    bindGroup.BindBuffer("BakedHeights", patch.m_hBakedHeights);
    bindGroup.BindBuffer("BakedNormals", patch.m_hBakedNormals);

    pRenderContext->Dispatch(uiGroups, uiGroups, 1).AssertSuccess();
  }

  // Free transient buffers after commands are recorded
  pDevice->DestroyBuffer(hSourceBuffer);
  pDevice->DestroyBuffer(hSourceMask);
  pDevice->DestroyBuffer(hBrushBuffer);

  patch.m_bDirty = false;
  patch.m_bPublishDirty = true;

  // The terrain is a static shadow caster whose shape changed in place, so the virtual shadow map's cached pages over
  // it hold the old ground until told. Heights stay within the height image's range, moved by brushes; the box allows
  // for brushes that cut or build well past it.
  {
    const float fSize = static_cast<float>(patch.m_uiCellsPerSide) * patch.m_fGridSpacing;
    constexpr float fBrushMargin = 100.0f;
    const plBoundingBox localBox = plBoundingBox::MakeFromMinMax(plVec3(0.0f, 0.0f, -fBrushMargin), plVec3(fSize, fSize, plMath::Max(patch.m_fHeightScale, 0.0f) + fBrushMargin));

    plBoundingBox worldBox = plBoundingBox::MakeInvalid();
    plVec3 corners[8];
    localBox.GetCorners(corners);
    for (const plVec3& vCorner : corners)
      worldBox.ExpandToInclude(patch.m_GlobalTransform.TransformPosition(vCorner));

    plVirtualShadowPool::InvalidateStaticCasters(GetWorld(), worldBox);
  }

  if (patch.m_bNeedsColliderReadback && patch.m_pHeightReadback != nullptr)
  {
    patch.m_pHeightReadback->ReadbackBuffer(*pCommandEncoder, patch.m_hBakedHeights);
    if (patch.m_pMaskReadback != nullptr)
      patch.m_pMaskReadback->ReadbackBuffer(*pCommandEncoder, patch.m_hBakedMask);
    patch.m_bReadbackPending = true;
    patch.m_bColliderDataReady = false;
  }
}

void plTerrainSystem::SetNeedsColliderReadback(plUInt32 uiPatchIndex, bool bEnable)
{
  if (uiPatchIndex < m_Patches.GetCount())
    m_Patches[uiPatchIndex].m_bNeedsColliderReadback = bEnable;
}

bool plTerrainSystem::IsColliderDataReady(plUInt32 uiPatchIndex) const
{
  return (uiPatchIndex < m_Patches.GetCount()) && m_Patches[uiPatchIndex].m_bColliderDataReady;
}

plArrayPtr<const float> plTerrainSystem::GetCpuBakedHeights(plUInt32 uiPatchIndex) const
{
  if (uiPatchIndex < m_Patches.GetCount())
    return m_Patches[uiPatchIndex].m_CpuBakedHeights.GetArrayPtr();
  return {};
}

plArrayPtr<const plUInt8> plTerrainSystem::GetCpuBakedMaterialIndices(plUInt32 uiPatchIndex) const
{
  if (uiPatchIndex < m_Patches.GetCount())
    return m_Patches[uiPatchIndex].m_CpuDominantMaterialIndices.GetArrayPtr();
  return {};
}

void plTerrainSystem::ClearColliderDataReady(plUInt32 uiPatchIndex)
{
  if (uiPatchIndex < m_Patches.GetCount())
  {
    m_Patches[uiPatchIndex].m_bColliderDataReady = false;
    m_Patches[uiPatchIndex].m_bColliderUpToDate = true;
  }
}

void plTerrainSystem::ProcessPendingHeightfieldReadbacks()
{
  for (auto& patch : m_Patches)
  {
    if (!patch.m_bInUse || !patch.m_bReadbackPending || patch.m_pHeightReadback == nullptr)
      continue;

    const plEnum<plGALAsyncResult> heightResult = patch.m_pHeightReadback->GetReadbackResult(plTime::MakeZero());
    if (heightResult == plGALAsyncResult::Expired)
    {
      // GPU result was not consumed in time; will re-issue on next dirty bake.
      patch.m_bReadbackPending = false;
      continue;
    }
    if (heightResult != plGALAsyncResult::Ready)
      continue;

    // Also check mask readback if present; if not yet ready, wait.
    if (patch.m_pMaskReadback != nullptr)
    {
      const plEnum<plGALAsyncResult> maskResult = patch.m_pMaskReadback->GetReadbackResult(plTime::MakeZero());
      if (maskResult == plGALAsyncResult::Expired)
      {
        patch.m_bReadbackPending = false;
        continue;
      }
      if (maskResult != plGALAsyncResult::Ready)
        continue;
    }

    PL_PROFILE_SCOPE("HeightfieldReadback");

    const plUInt32 C = patch.m_uiCellsPerSide;
    const plUInt32 S = C + 9; // stored stride including 4-vertex border on each side
    // Jolt requires a vertex count that is a multiple of 4; pad render vertex count (C+1) up to the next multiple.
    const plUInt32 uiJoltN = ((C + 1) + 3u) & ~3u;

    // Process height data.
    {
      plArrayPtr<const plUInt8> rawMemory;
      auto lock = patch.m_pHeightReadback->LockBuffer(rawMemory);
      if (!lock)
        continue;

      const float* pStoredHeights = reinterpret_cast<const float*>(rawMemory.GetPtr());
      patch.m_CpuBakedHeights.SetCountUninitialized(uiJoltN * uiJoltN);
      for (plUInt32 row = 0; row < uiJoltN; ++row)
      {
        plMemoryUtils::Copy(patch.m_CpuBakedHeights.GetData() + row * uiJoltN, pStoredHeights + (4 + row) * S + 4, uiJoltN);
      }
    }

    // Process mask data: extract dominant material index (slot 0 of sorted mask) per physics vertex.
    if (patch.m_pMaskReadback != nullptr)
    {
      plArrayPtr<const plUInt8> rawMemory;
      auto lock = patch.m_pMaskReadback->LockBuffer(rawMemory);
      if (lock)
      {
        const plUInt32* pStoredMask = reinterpret_cast<const plUInt32*>(rawMemory.GetPtr());
        // Each vertex is 2 uints (uint2); the dominant index is bits [7:0] of the first uint.
        patch.m_CpuDominantMaterialIndices.SetCountUninitialized(uiJoltN * uiJoltN);
        for (plUInt32 row = 0; row < uiJoltN; ++row)
        {
          for (plUInt32 col = 0; col < uiJoltN; ++col)
          {
            const plUInt32 storedIdx = (4 + row) * S + (4 + col);
            // uint2 is stored as 2 consecutive uint32s; first uint's low byte = dominant material index.
            const plUInt8 dominantIdx = static_cast<plUInt8>(pStoredMask[storedIdx * 2] & 0xFFu);
            patch.m_CpuDominantMaterialIndices[row * uiJoltN + col] = dominantIdx;
          }
        }
      }
    }

    patch.m_bReadbackPending = false;
    patch.m_bColliderDataReady = true;
  }
}

plUInt32 plTerrainSystem::CreateVoxelVolume(plUInt32 uiResolution, float fVoxelSize)
{
  PL_PROFILE_SCOPE("CreateVoxelVolume");

  plUInt32 uiIndex = plInvalidIndex;
  for (plUInt32 i = 0; i < m_VoxelVolumes.GetCount(); ++i)
  {
    if (!m_VoxelVolumes[i].m_bInUse)
    {
      uiIndex = i;
      break;
    }
  }
  if (uiIndex == plInvalidIndex)
  {
    uiIndex = m_VoxelVolumes.GetCount();
    m_VoxelVolumes.ExpandAndGetRef();
  }

  plTerrainData_Voxel& vol = m_VoxelVolumes[uiIndex];
  vol.m_uiResolution = uiResolution;
  vol.m_uiStoredResolution = (uiResolution + 7u) & ~7u;
  vol.m_uiVoxelResolution = (vol.m_uiStoredResolution + 2u + 7u) & ~7u; // add 1-voxel border each side, round total to multiple of 8
  vol.m_fVoxelSize = fVoxelSize;
  vol.m_bInUse = true;
  vol.m_bDirty = true;
  vol.m_bMeshDataReady = false;
  vol.m_bGpuMeshReady = false;
  vol.m_bNeedsCollisionReadback = false;
  vol.m_bCollisionReadbackPending = false;
  vol.m_uiBrushOverlapHash = 0;
  vol.m_uiCpuMeshVertexCount = 0;
  vol.m_uiCpuMeshPrimitiveCount = 0;

  const plUInt32 uiStoredN = vol.m_uiStoredResolution;
  const plUInt32 uiVoxelN = vol.m_uiVoxelResolution; // = uiStoredN + 8; always divisible by 8
  const plUInt32 uiPackedCount = uiVoxelN * uiVoxelN * uiVoxelN / 8;

  plGALDevice* pDevice = plGALDevice::GetDefaultDevice();

  // Voxel buffer (UAV in bake CS, SRV in mesh build CS)
  {
    plGALBufferCreationDescription bufDesc;
    bufDesc.m_uiStructSize = sizeof(plUInt32);
    bufDesc.m_uiTotalSize = uiPackedCount * sizeof(plUInt32);
    bufDesc.m_BufferFlags = plGALBufferUsageFlags::StructuredBuffer | plGALBufferUsageFlags::ShaderResource | plGALBufferUsageFlags::UnorderedAccess;
    bufDesc.m_ResourceAccess.m_bImmutable = false;
    vol.m_hBakedVoxels = pDevice->CreateBuffer(bufDesc);
  }

  // Per-voxel SDF buffer (UAV in bake CS, SRV in Pass1). One float per voxel, unpacked.
  {
    plGALBufferCreationDescription bufDesc;
    bufDesc.m_uiStructSize = sizeof(float);
    bufDesc.m_uiTotalSize = uiVoxelN * uiVoxelN * uiVoxelN * sizeof(float);
    bufDesc.m_BufferFlags = plGALBufferUsageFlags::StructuredBuffer | plGALBufferUsageFlags::ShaderResource | plGALBufferUsageFlags::UnorderedAccess;
    bufDesc.m_ResourceAccess.m_bImmutable = false;
    vol.m_hBakedVoxelDist = pDevice->CreateBuffer(bufDesc);
    vol.m_hBakedVoxelDistScratch = pDevice->CreateBuffer(bufDesc);
  }

  // GPU mesh output buffers (written by surface nets shaders, read back to CPU on demand).
  // Vertices: one pre-indexed slot per cell; cells = (N+1)³ (cells 0..N cover the volume bounds
  // [0, N*GridSpacing] flush on both sides; cells 0 and N use border voxels for corner samples).
  // Indices: worst-case 3 axes × (N+1)² edges per layer × (N+1) layers × 6 indices per quad.
  const plUInt32 uiCells = uiStoredN + 1u;
  const plUInt32 uiMaxCells = uiCells * uiCells * uiCells;
  const plUInt32 uiMaxVertices = uiMaxCells;
  const plUInt32 uiMaxIndices = uiMaxCells * 18u;

  {
    plGALBufferCreationDescription bufDesc;
    bufDesc.m_uiStructSize = sizeof(VoxelGpuVertex);
    bufDesc.m_uiTotalSize = uiMaxVertices * sizeof(VoxelGpuVertex);
    bufDesc.m_BufferFlags = plGALBufferUsageFlags::StructuredBuffer | plGALBufferUsageFlags::UnorderedAccess | plGALBufferUsageFlags::ShaderResource;
    bufDesc.m_ResourceAccess.m_bImmutable = false;
    vol.m_hGpuMeshVertices = pDevice->CreateBuffer(bufDesc);
  }
  {
    plGALBufferCreationDescription bufDesc;
    bufDesc.m_uiStructSize = sizeof(plUInt32);
    bufDesc.m_uiTotalSize = uiMaxIndices * sizeof(plUInt32);
    bufDesc.m_BufferFlags = plGALBufferUsageFlags::StructuredBuffer | plGALBufferUsageFlags::UnorderedAccess | plGALBufferUsageFlags::ShaderResource;
    bufDesc.m_ResourceAccess.m_bImmutable = false;
    vol.m_hGpuMeshIndices = pDevice->CreateBuffer(bufDesc);
  }
  {
    plGALBufferCreationDescription bufDesc;
    bufDesc.m_uiStructSize = sizeof(VoxelMeshCounts);
    bufDesc.m_uiTotalSize = sizeof(VoxelMeshCounts);
    bufDesc.m_BufferFlags = plGALBufferUsageFlags::StructuredBuffer | plGALBufferUsageFlags::UnorderedAccess | plGALBufferUsageFlags::ShaderResource;
    bufDesc.m_ResourceAccess.m_bImmutable = false;
    vol.m_hGpuMeshCounts = pDevice->CreateBuffer(bufDesc);
  }
  {
    // Indirect draw args: 4 uints (VertexCount, InstanceCount, StartVertex, StartInstance).
    // ByteAddressBuffer because DX11 forbids combining DrawIndirect with StructuredBuffer.
    plGALBufferCreationDescription bufDesc;
    bufDesc.m_uiStructSize = sizeof(plUInt32);
    bufDesc.m_uiTotalSize = 4 * sizeof(plUInt32);
    bufDesc.m_BufferFlags = plGALBufferUsageFlags::ByteAddressBuffer | plGALBufferUsageFlags::UnorderedAccess | plGALBufferUsageFlags::DrawIndirect;
    bufDesc.m_ResourceAccess.m_bImmutable = false;
    const plUInt32 zero[4] = {0, 1, 0, 0};
    vol.m_hGpuMeshDrawArgs = pDevice->CreateBuffer(bufDesc, plMakeArrayPtr(zero).ToByteArray());
  }

  vol.m_CpuMeshVertices.SetCount(uiMaxVertices);
  vol.m_CpuMeshIndices.SetCount(uiMaxIndices);

  vol.m_pMeshVertexReadback = PL_DEFAULT_NEW(plGALReadbackBufferHelper);
  vol.m_pMeshIndexReadback = PL_DEFAULT_NEW(plGALReadbackBufferHelper);
  vol.m_pMeshCountReadback = PL_DEFAULT_NEW(plGALReadbackBufferHelper);

  return uiIndex;
}

void plTerrainSystem::RemoveVoxelVolume(plUInt32 uiIndex)
{
  PL_LOCK(m_Mutex);
  m_QueuedVoxelVolumesToDelete.PushBack(uiIndex);
}

plTerrainData_Voxel& plTerrainSystem::ModifyVoxelVolume(plUInt32 uiIndex)
{
  auto& vol = m_VoxelVolumes[uiIndex];
  vol.m_bDirty = true;
  return vol;
}

bool plTerrainSystem::IsVoxelMeshDataReady(plUInt32 uiIndex) const
{
  return (uiIndex < m_VoxelVolumes.GetCount()) && m_VoxelVolumes[uiIndex].m_bMeshDataReady;
}

void plTerrainSystem::ClearVoxelMeshDataReady(plUInt32 uiIndex)
{
  if (uiIndex < m_VoxelVolumes.GetCount())
  {
    m_VoxelVolumes[uiIndex].m_bMeshDataReady = false;
  }
}

plArrayPtr<const VoxelGpuVertex> plTerrainSystem::GetCpuMeshVertices(plUInt32 uiIndex) const
{
  if (uiIndex < m_VoxelVolumes.GetCount())
  {
    return m_VoxelVolumes[uiIndex].m_CpuMeshVertices.GetArrayPtr();
  }

  return {};
}

plArrayPtr<const plUInt32> plTerrainSystem::GetCpuMeshIndices(plUInt32 uiIndex) const
{
  if (uiIndex < m_VoxelVolumes.GetCount())
  {
    return m_VoxelVolumes[uiIndex].m_CpuMeshIndices.GetArrayPtr();
  }

  return {};
}

plUInt32 plTerrainSystem::GetCpuMeshVertexCount(plUInt32 uiIndex) const
{
  if (uiIndex < m_VoxelVolumes.GetCount())
  {
    return m_VoxelVolumes[uiIndex].m_uiCpuMeshVertexCount;
  }

  return 0;
}

plUInt32 plTerrainSystem::GetCpuMeshPrimitiveCount(plUInt32 uiIndex) const
{
  if (uiIndex < m_VoxelVolumes.GetCount())
  {
    return m_VoxelVolumes[uiIndex].m_uiCpuMeshPrimitiveCount;
  }

  return 0;
}

bool plTerrainSystem::IsGpuMeshReady(plUInt32 uiIndex) const
{
  return (uiIndex < m_VoxelVolumes.GetCount()) && m_VoxelVolumes[uiIndex].m_bGpuMeshReady;
}

plGALBufferHandle plTerrainSystem::GetGpuMeshVertexBuffer(plUInt32 uiIndex) const
{
  if (uiIndex < m_VoxelVolumes.GetCount())
  {
    return m_VoxelVolumes[uiIndex].m_hGpuMeshVertices;
  }

  return {};
}

plGALBufferHandle plTerrainSystem::GetGpuMeshDrawArgsBuffer(plUInt32 uiIndex) const
{
  if (uiIndex < m_VoxelVolumes.GetCount())
  {
    return m_VoxelVolumes[uiIndex].m_hGpuMeshDrawArgs;
  }
  return {};
}

plGALBufferHandle plTerrainSystem::GetGpuMeshIndexBuffer(plUInt32 uiIndex) const
{
  if (uiIndex < m_VoxelVolumes.GetCount())
  {
    return m_VoxelVolumes[uiIndex].m_hGpuMeshIndices;
  }

  return {};
}

void plTerrainSystem::SetNeedsCollisionReadback(plUInt32 uiIndex, bool bEnable)
{
  if (uiIndex < m_VoxelVolumes.GetCount())
  {
    m_VoxelVolumes[uiIndex].m_bNeedsCollisionReadback = bEnable;
  }
}

plUInt64 plTerrainSystem::ComputeVoxelOverlapHash(const plTerrainData_Voxel& vol) const
{
  const plTransform invTrans = vol.m_GlobalTransform.GetInverse();
  const float fSize = (float)vol.m_uiResolution * vol.m_fVoxelSize;

  plHashStreamWriter64 writer;

  for (plUInt32 i = 0; i < m_PointBrushes.GetCount(); ++i)
  {
    const auto& brush = m_PointBrushes[i];
    if (!brush.m_bInUse || !brush.m_bAffectVoxels)
      continue;

    if (!brush.m_IncludeTags.IsEmpty() && !brush.m_IncludeTags.IsAnySet(vol.m_Tags))
      continue;

    const plVec3 vLocalCenter = invTrans * brush.m_vPosition;
    const float fConservativeRadius = plMath::Sqrt(brush.m_vHalfExtents.x * brush.m_vHalfExtents.x + brush.m_vHalfExtents.y * brush.m_vHalfExtents.y) + brush.m_fInnerRadius + brush.m_fOuterRadius;

    // 2D XY footprint test against [0, fSize]^2
    const float fDx = vLocalCenter.x - plMath::Clamp(vLocalCenter.x, 0.0f, fSize);
    const float fDy = vLocalCenter.y - plMath::Clamp(vLocalCenter.y, 0.0f, fSize);
    if (fDx * fDx + fDy * fDy > fConservativeRadius * fConservativeRadius)
      continue;

    writer << i;
    writer << brush.m_vPosition.x << brush.m_vPosition.y << brush.m_vPosition.z;
    writer << brush.m_qRotation.x << brush.m_qRotation.y << brush.m_qRotation.z << brush.m_qRotation.w;
    writer << brush.m_vHalfExtents.x << brush.m_vHalfExtents.y;
    writer << brush.m_fHalfExtentZ << brush.m_fHalfExtentYTop;
    writer << brush.m_fInnerRadius << brush.m_fOuterRadius << brush.m_fFalloff;
    writer << brush.m_eModifyMode.GetValue();
    writer << brush.m_uiMaterialIndex << brush.m_fMaterialStrength;
    writer << brush.m_fNoise << brush.m_fNoiseScale;
    writer << brush.m_iPriority;
    brush.m_IncludeTags.Save(writer);
  }

  writer << vol.m_fFillHeight;
  vol.m_Tags.Save(writer);

  return writer.GetHashValue();
}

void plTerrainSystem::UpdateVoxels(plUInt32 uiIndex, plRenderContext* pRenderContext, plGALDevice* pDevice, plGALCommandEncoder* pCommandEncoder)
{
  PL_PROFILE_SCOPE("UpdateVoxels");

  auto& vol = m_VoxelVolumes[uiIndex];

  const plTransform invTrans = vol.m_GlobalTransform.GetInverse();
  const float fSize = (float)vol.m_uiResolution * vol.m_fVoxelSize;

  const plMat3 mInvVolumeRot = vol.m_GlobalTransform.m_qRotation.GetAsMat3().GetTranspose();

  plHybridArray<TerrainBrushData, 16> brushCPUData;
  for (const auto& brush : m_PointBrushes)
  {
    if (!brush.m_bInUse || !brush.m_bAffectVoxels)
      continue;

    if (!brush.m_IncludeTags.IsEmpty() && !brush.m_IncludeTags.IsAnySet(vol.m_Tags))
      continue;

    if (brush.m_eModifyMode == plTerrainModifyMode::OnlyPaint2D)
      continue;

    const plVec3 vLocalCenter = invTrans * brush.m_vPosition;
    const float fConservativeRadius = plMath::Sqrt(brush.m_vHalfExtents.x * brush.m_vHalfExtents.x + brush.m_vHalfExtents.y * brush.m_vHalfExtents.y + brush.m_fHalfExtentZ * brush.m_fHalfExtentZ) + brush.m_fInnerRadius + brush.m_fOuterRadius;

    // 2D XY footprint test — conservative sphere radius bounds the 3D brush volume
    const float fDx = vLocalCenter.x - plMath::Clamp(vLocalCenter.x, 0.0f, fSize);
    const float fDy = vLocalCenter.y - plMath::Clamp(vLocalCenter.y, 0.0f, fSize);
    if (fDx * fDx + fDy * fDy > fConservativeRadius * fConservativeRadius)
      continue;

    TerrainBrushData& bd = brushCPUData.ExpandAndGetRef();
    bd.Position = vLocalCenter;
    bd.HalfExtentX = brush.m_vHalfExtents.x;
    bd.HalfExtentYBottom = brush.m_vHalfExtents.y;
    bd.HalfExtentYTop = brush.m_fHalfExtentYTop;
    bd.InnerRadius = brush.m_fInnerRadius;
    bd.OuterRadius = plMath::Max(brush.m_fOuterRadius, 0.0001f);
    bd.Falloff = brush.m_fFalloff;
    bd.ModifyMode = brush.m_eModifyMode.GetValue();
    bd.MaterialIndex = brush.m_uiMaterialIndex;
    bd.MaterialStrength = brush.m_fMaterialStrength;
    bd.Noise = brush.m_fNoise;
    bd.NoiseScale = brush.m_fNoiseScale;
    bd.Priority = static_cast<float>(brush.m_iPriority);
    {
      const plUInt16 uiRawZ = plFloat16(brush.m_fHalfExtentZ).GetRawData();
      bd.HalfExtentZLow = static_cast<plUInt8>(uiRawZ & 0xFFu);
      bd.HalfExtentZHigh = static_cast<plUInt8>(uiRawZ >> 8u);
    }

    const plMat3 mInvLocalBrushRot = (mInvVolumeRot * brush.m_qRotation.GetAsMat3()).GetTranspose();
    bd.InvRotRow0 = mInvLocalBrushRot.GetRow(0);
    bd.InvRotRow1 = mInvLocalBrushRot.GetRow(1);
    bd.InvRotRow2 = mInvLocalBrushRot.GetRow(2);
  }

  // Primary sort: priority ascending. Within same priority: same order as heightfields.
  brushCPUData.Sort([](const TerrainBrushData& a, const TerrainBrushData& b) -> bool
    {
      if (a.Priority != b.Priority)
        return a.Priority < b.Priority;
      if (a.ModifyMode != b.ModifyMode)
        return a.ModifyMode < b.ModifyMode;
      if (a.ModifyMode == 1u)
        return a.Position.z > b.Position.z;
      return a.Position.z < b.Position.z; });

  const plUInt32 uiNumBrushes = brushCPUData.GetCount();
  auto hBrushBuffer = CreateBrushBuffer(brushCPUData, pDevice, pCommandEncoder);

  pRenderContext->BindShader(m_hVoxelBakeShader);

  VoxelBakeConstants constants = {};
  const plUInt32 uiSN = vol.m_uiStoredResolution;
  const plUInt32 uiVN = vol.m_uiVoxelResolution;
  constants.GridSpacing = vol.m_fVoxelSize;
  constants.VertexIdxPitch = uiSN;
  constants.VoxelResolution = uiVN;
  constants.BrushCount = uiNumBrushes;
  constants.InitialSolid = vol.m_uiInitialSolid;
  // Convert world-space fill height to local voxel space (assumes no significant rotation).
  constants.FillHeight = (vol.m_fFillHeight - vol.m_GlobalTransform.m_vPosition.z) / vol.m_GlobalTransform.m_vScale.z;
  constants.PatchOriginX = vol.m_GlobalTransform.m_vPosition.x;
  constants.PatchOriginY = vol.m_GlobalTransform.m_vPosition.y;
  constants.PatchOriginZ = vol.m_GlobalTransform.m_vPosition.z;

  pRenderContext->SetPushConstants("VoxelBakeConstants", constants);

  plBindGroupBuilder& bindGroup = pRenderContext->GetBindGroup(PL_GAL_BIND_GROUP_DRAW_CALL);
  bindGroup.BindBuffer("BakedVoxels", vol.m_hBakedVoxels);
  bindGroup.BindBuffer("BakedVoxelDist", vol.m_hBakedVoxelDist);
  bindGroup.BindBuffer("Brushes", hBrushBuffer);

  const plUInt32 uiGroupsX = (uiVN / 8u + 3u) / 4u; // X covers packed width (uiVN/8); uiVN always divisible by 8
  const plUInt32 uiGroups = (uiVN + 3u) / 4u;
  pRenderContext->Dispatch(uiGroupsX, uiGroups, uiGroups).AssertSuccess();

  pDevice->DestroyBuffer(hBrushBuffer);

  vol.m_bDirty = false;

  // SDF blur pass: 3x3x3 box blur of the baked distances. Resyncs nibbles from blurred sign.
  // Rounds off thin spikes and corner-only connections; runs first so the cleanup pass below
  // operates on already-smoothed connectivity.
  {
    pRenderContext->BindShader(m_hVoxelBlurDistShader);

    VoxelBakeConstants c = {};
    c.VoxelResolution = uiVN;
    c.SmoothFactor = 0.3f; // blur weight: 0 = passthrough, 1 = full 3³ average
    pRenderContext->SetPushConstants("VoxelBakeConstants", c);

    bindGroup.BindBuffer("BakedVoxelDistIn", vol.m_hBakedVoxelDist);
    bindGroup.BindBuffer("BakedVoxelDistOut", vol.m_hBakedVoxelDistScratch);
    bindGroup.BindBuffer("BakedVoxels", vol.m_hBakedVoxels);

    pRenderContext->Dispatch(uiGroupsX, uiGroups, uiGroups).AssertSuccess();
  }

  // Topology cleanup: drop voxels whose only neighbors are weak corner/edge attachments,
  // which would otherwise triangulate to spikes. Run several iterations because each pass
  // can reduce a kept voxel's neighbor count below the threshold, exposing further weak
  // voxels. Each iteration reads its dist input as a stable snapshot (SRV) and writes the
  // culled result to the other dist buffer, while patching BakedVoxels in place. Runs after
  // blur so the smoothing pass cannot resurrect culled voxels.
  const plUInt32 uiCleanupIterations = 3;
  plGALBufferHandle hCleanupSrc = vol.m_hBakedVoxelDistScratch;
  plGALBufferHandle hCleanupDst = vol.m_hBakedVoxelDist;
  {
    pRenderContext->BindShader(m_hVoxelCleanupShader);

    VoxelBakeConstants c = {};
    c.GridSpacing = vol.m_fVoxelSize;
    c.VoxelResolution = uiVN;
    pRenderContext->SetPushConstants("VoxelBakeConstants", c);

    for (plUInt32 it = 0; it < uiCleanupIterations; ++it)
    {
      bindGroup.BindBuffer("BakedVoxelDistIn", hCleanupSrc);
      bindGroup.BindBuffer("BakedVoxelDistOut", hCleanupDst);
      bindGroup.BindBuffer("BakedVoxels", vol.m_hBakedVoxels);

      pRenderContext->Dispatch(uiGroupsX, uiGroups, uiGroups).AssertSuccess();

      plMath::Swap(hCleanupSrc, hCleanupDst);
    }
  }
  // After the swap on the final iteration hCleanupSrc points at the buffer that holds the
  // most recent cleanup output — surface nets reads from there.
  const plGALBufferHandle hFinalVoxelDist = hCleanupSrc;

  // Reset PrimitiveCount before Pass2's atomic-adds. Uses the same InterlockedExchange path Pass2
  // increments through, so the addressing matches exactly — a plain struct assignment did not
  // actually clear the field, causing each rebuild to accumulate onto the previous frame's count.
  {
    pRenderContext->BindShader(m_hVoxelMeshClearShader);
    bindGroup.BindBuffer("OutCounts", vol.m_hGpuMeshCounts);
    pRenderContext->Dispatch(1, 1, 1).AssertSuccess();
  }

  // Surface Nets Pass 1: compute one vertex per active cell, pre-indexed at (N+1)³ slots.
  {
    VoxelBakeConstants c = {};
    c.GridSpacing = vol.m_fVoxelSize;
    c.VertexIdxPitch = vol.m_uiStoredResolution;
    c.VoxelResolution = vol.m_uiVoxelResolution;
    pRenderContext->SetPushConstants("VoxelBakeConstants", c);
    pRenderContext->BindShader(m_hVoxelSurfaceNetsPass1Shader);
    bindGroup.BindBuffer("BakedVoxels", vol.m_hBakedVoxels);
    bindGroup.BindBuffer("BakedVoxelDist", hFinalVoxelDist);
    bindGroup.BindBuffer("OutVertices", vol.m_hGpuMeshVertices);
    const plUInt32 uiPass1Groups = (vol.m_uiStoredResolution + 1u + 3u) / 4u;
    pRenderContext->Dispatch(uiPass1Groups, uiPass1Groups, uiPass1Groups).AssertSuccess();
  }

  // Surface Nets Pass 2: emit quads for each sign-change edge (3 axis dispatches).
  // Rebinding OutVertices as SRV in Pass2's shader declaration flushes the Pass1 UAV write.
  {
    pRenderContext->BindShader(m_hVoxelSurfaceNetsPass2Shader);
    const plUInt32 uiPass2Groups = (vol.m_uiStoredResolution + 1u + 3u) / 4u;
    for (plUInt32 axis = 0; axis < 3; ++axis)
    {
      VoxelBakeConstants c = {};
      c.GridSpacing = vol.m_fVoxelSize;
      c.VertexIdxPitch = vol.m_uiStoredResolution;
      c.VoxelResolution = vol.m_uiVoxelResolution;
      c.EdgeAxis = axis;
      pRenderContext->SetPushConstants("VoxelBakeConstants", c);
      bindGroup.BindBuffer("BakedVoxels", vol.m_hBakedVoxels);
      bindGroup.BindBuffer("BakedVoxelDist", hFinalVoxelDist);
      bindGroup.BindBuffer("OutVertices", vol.m_hGpuMeshVertices);
      bindGroup.BindBuffer("OutIndices", vol.m_hGpuMeshIndices);
      bindGroup.BindBuffer("OutCounts", vol.m_hGpuMeshCounts);
      pRenderContext->Dispatch(uiPass2Groups, uiPass2Groups, uiPass2Groups).AssertSuccess();
    }
  }

  // Fill the indirect draw args buffer from the just-written PrimitiveCount. Same pass barrier guarantees
  // the renderer sees args matching the current vertex/index buffer contents — no readback latency window.
  {
    pRenderContext->BindShader(m_hVoxelFillDrawArgsShader);
    bindGroup.BindBuffer("InCounts", vol.m_hGpuMeshCounts);
    bindGroup.BindBuffer("OutDrawArgs", vol.m_hGpuMeshDrawArgs);
    pRenderContext->Dispatch(1, 1, 1).AssertSuccess();
  }

  // Rendering uses indirect draw with GPU-filled args, so it doesn't need any readback. Only the
  // collision flow needs CPU-side data — and only then do we pay for the counts/vertex/index readback.
  if (vol.m_bNeedsCollisionReadback && !vol.m_bCollisionReadbackPending)
  {
    vol.m_pMeshCountReadback->ReadbackBuffer(*pCommandEncoder, vol.m_hGpuMeshCounts);
    vol.m_pMeshVertexReadback->ReadbackBuffer(*pCommandEncoder, vol.m_hGpuMeshVertices);
    vol.m_pMeshIndexReadback->ReadbackBuffer(*pCommandEncoder, vol.m_hGpuMeshIndices);
    vol.m_bCollisionReadbackPending = true;
  }
  vol.m_bMeshDataReady = false;
  vol.m_bGpuMeshReady = true;
}

void plTerrainSystem::ProcessPendingMeshReadbacks()
{
  for (auto& vol : m_VoxelVolumes)
  {
    if (!vol.m_bInUse)
      continue;

    // Collision path: only when explicitly requested. Counts, vertex and index readbacks are kicked
    // together; finalize when all three have landed.
    if (vol.m_bCollisionReadbackPending)
    {
      const plEnum<plGALAsyncResult> countResult = vol.m_pMeshCountReadback->GetReadbackResult(plTime::MakeZero());
      const plEnum<plGALAsyncResult> vertResult = vol.m_pMeshVertexReadback->GetReadbackResult(plTime::MakeZero());
      const plEnum<plGALAsyncResult> idxResult = vol.m_pMeshIndexReadback->GetReadbackResult(plTime::MakeZero());

      if (countResult == plGALAsyncResult::Expired || vertResult == plGALAsyncResult::Expired || idxResult == plGALAsyncResult::Expired)
      {
        vol.m_bCollisionReadbackPending = false;
        vol.m_bNeedsCollisionReadback = false;
      }
      else if (countResult == plGALAsyncResult::Ready && vertResult == plGALAsyncResult::Ready && idxResult == plGALAsyncResult::Ready)
      {
        PL_PROFILE_SCOPE("VoxelCollisionReadback");

        // Pull primitive count first — index copy size depends on it.
        {
          plArrayPtr<const plUInt8> rawMemory;
          auto lock = vol.m_pMeshCountReadback->LockBuffer(rawMemory);
          if (lock)
          {
            const VoxelMeshCounts* pCounts = reinterpret_cast<const VoxelMeshCounts*>(rawMemory.GetPtr());
            const plUInt32 uiCells = vol.m_uiStoredResolution + 1u;
            vol.m_uiCpuMeshVertexCount = uiCells * uiCells * uiCells;
            vol.m_uiCpuMeshPrimitiveCount = pCounts->PrimitiveCount;
          }
        }

        // Copy vertex data.
        {
          plArrayPtr<const plUInt8> rawMemory;
          auto lock = vol.m_pMeshVertexReadback->LockBuffer(rawMemory);
          if (lock)
          {
            vol.m_CpuMeshVertices.SetCount(vol.m_uiCpuMeshVertexCount);
            plMemoryUtils::Copy(vol.m_CpuMeshVertices.GetData(), reinterpret_cast<const VoxelGpuVertex*>(rawMemory.GetPtr()), vol.m_uiCpuMeshVertexCount);
          }
        }

        // Copy index data.
        {
          plArrayPtr<const plUInt8> rawMemory;
          auto lock = vol.m_pMeshIndexReadback->LockBuffer(rawMemory);
          if (lock)
          {
            const plUInt32 uiIndexCount = vol.m_uiCpuMeshPrimitiveCount * 3;
            vol.m_CpuMeshIndices.SetCountUninitialized(uiIndexCount);
            plMemoryUtils::Copy(vol.m_CpuMeshIndices.GetData(), reinterpret_cast<const plUInt32*>(rawMemory.GetPtr()), uiIndexCount);
          }
        }

        vol.m_bCollisionReadbackPending = false;
        vol.m_bNeedsCollisionReadback = false;
        vol.m_bMeshDataReady = true;
      }
    }
  }
}

void plTerrainSystem::FrameCleanup()
{
  PL_LOCK(m_Mutex);

  for (plUInt32 idx : m_QueuedHeightfieldsToDelete)
  {
    RemoveHeightfield(idx);
  }
  m_QueuedHeightfieldsToDelete.Clear();

  for (plUInt32 idx : m_QueuedVoxelVolumesToDelete)
  {
    if (idx >= m_VoxelVolumes.GetCount())
      continue;
    auto& vol = m_VoxelVolumes[idx];
    plGALDevice* pDevice = plGALDevice::GetDefaultDevice();
    if (!vol.m_hBakedVoxels.IsInvalidated())
    {
      pDevice->DestroyBuffer(vol.m_hBakedVoxels);
      vol.m_hBakedVoxels.Invalidate();
    }
    if (!vol.m_hBakedVoxelDist.IsInvalidated())
    {
      pDevice->DestroyBuffer(vol.m_hBakedVoxelDist);
      vol.m_hBakedVoxelDist.Invalidate();
    }
    if (!vol.m_hBakedVoxelDistScratch.IsInvalidated())
    {
      pDevice->DestroyBuffer(vol.m_hBakedVoxelDistScratch);
      vol.m_hBakedVoxelDistScratch.Invalidate();
    }
    if (!vol.m_hGpuMeshVertices.IsInvalidated())
    {
      pDevice->DestroyBuffer(vol.m_hGpuMeshVertices);
      vol.m_hGpuMeshVertices.Invalidate();
    }
    if (!vol.m_hGpuMeshIndices.IsInvalidated())
    {
      pDevice->DestroyBuffer(vol.m_hGpuMeshIndices);
      vol.m_hGpuMeshIndices.Invalidate();
    }
    if (!vol.m_hGpuMeshCounts.IsInvalidated())
    {
      pDevice->DestroyBuffer(vol.m_hGpuMeshCounts);
      vol.m_hGpuMeshCounts.Invalidate();
    }
    if (!vol.m_hGpuMeshDrawArgs.IsInvalidated())
    {
      pDevice->DestroyBuffer(vol.m_hGpuMeshDrawArgs);
      vol.m_hGpuMeshDrawArgs.Invalidate();
    }
    PL_DEFAULT_DELETE(vol.m_pMeshVertexReadback);
    PL_DEFAULT_DELETE(vol.m_pMeshIndexReadback);
    PL_DEFAULT_DELETE(vol.m_pMeshCountReadback);
    vol.m_CpuMeshVertices.Clear();
    vol.m_CpuMeshIndices.Clear();
    vol.m_bInUse = false;
    vol.m_bMeshDataReady = false;
    vol.m_bGpuMeshReady = false;
    vol.m_bCollisionReadbackPending = false;
    vol.m_bNeedsCollisionReadback = false;
  }
  m_QueuedVoxelVolumesToDelete.Clear();
}