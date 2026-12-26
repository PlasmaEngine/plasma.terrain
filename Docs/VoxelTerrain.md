# Voxel terrain capacity

The **Resolution** property uses the same choices as heightfields. Surface nets uses cubic buffers. Set the console variable **Terrain.VoxelBufferMiB** before loading a scene to limit the seven primary GPU buffers per new volume. The default is 512 MiB.

| Resolution | Primary GPU payload | Admission |
| --- | ---: | --- |
| 32 | 5.18 MiB | Default |
| 64 | 38.64 MiB | Default |
| 128 | 298.82 MiB | Default |
| 256 | 2350.75 MiB | Requires at least 2351 MiB and device support |
| 512 | 18650.00 MiB | Exceeds the renderer size limit for both mesh buffers |

The estimate excludes allocator overhead, temporary brush uploads, other volumes, staging, CPU meshes and physics shapes. Budget for each of those separately. At 128, the full collision staging buffers alone can add about 278 MiB. A live resize allocates the replacement while the previous volume is still resident. Changing the limit leaves existing volumes alone.

A refused resize retains the previous volume. On activation a rejected volume logs an error and stays inactive until a supported resolution is set or the component is reactivated. Device allocation can still fail below the budget. Raising this setting cannot admit a 512 grid.

Collision is requested during simulation. Physics keeps the previous shape until the current mesh copy completes. Disabling collision removes the body. A retry after an expired or incomplete copy uses the newest bake.
