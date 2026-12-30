"""Readers, writers and checks for the game's resource formats, used by the model converters.

`pc_*` read PC resources (drawable geometry, mesh buffers, skeletons, skinning, pose, physics damage
and fragment children), `native_*` and `gen9_*` build and verify the console forms, `resource_*` and
`page_layout` hold the RSC7 envelope and page rules, `shader_*` read the compiled shader database,
`texture_*` hold the texture version and writer fix-ups, and `bc_encode` is the BC texture encoder (it
needs numpy).
`inspect_pc_vehicle_pose` and `vehicle_material_checks` are the vehicle converter's pose and material
stages. None of these modules is a command; the CLIs in `tools/` import them.
"""
