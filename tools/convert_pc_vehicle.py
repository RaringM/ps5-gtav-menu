#!/usr/bin/env python3
"""Build vehicle component graphs from a verified PC source and runtime retail templates.

Only reviewed field layouts and verified user-supplied resources are consumed.
Every emitted component is independently read back, including relocated copies.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:
    sys.path.insert(0, str(_HERE))

import inspect_pc_vehicle_materials as material_runner  # noqa: E402
from gtavmenu_tools import drawable_contracts, vehicle_contracts, vehicle_templates  # noqa: E402
from gtavmenu_tools.asset_formats import AssetError, Limits, decode_resource  # noqa: E402
from gtavmenu_tools.assets import Budget, read_file  # noqa: E402
from gtavmenu_tools.host_paths import assets_dir, build_dir  # noqa: E402
from gtavmenu_tools.io import sha256_file  # noqa: E402
from gtavmenu_tools.resources import gen9_materials as native_materials  # noqa: E402
from gtavmenu_tools.resources import gen9_models as native_models  # noqa: E402
from gtavmenu_tools.resources import inspect_pc_vehicle_pose as pose_runner  # noqa: E402
from gtavmenu_tools.resources import (  # noqa: E402
    native_collision,
    native_collision_ownership,
    native_drawable_geometry,
    native_drawables,
    native_fragment,
    native_mesh,
    native_physics,
    native_resource_builder,
    native_skeleton,
    native_texture_references,
    native_vehicle_resource,
    pc_fragment_children,
    shader_constant_defaults,
    shader_database,
    shader_texture_policies,
    vehicle_material_checks,
)

ROOT = Path(__file__).resolve().parents[1]
TARGET_ID = "PPSA04264_01.010.002_DISC"
REFERENCE_CACHES = (
    "corpus/tornado6.pft",
    "corpus/banshee-a.pft",
    "corpus/decal-schema-a.pft",
    "corpus/vigero.pft",
    "corpus/trailersmall.pft",
    "corpus/trailers3.pft",
    "corpus/buc2_dl_camo2.pft",
    "corpus/cheb_skirts.pft",
    "corpus/nemesis.pft",
    "corpus/armytrailer_hi.pft",
)
NATIVE_EXECUTION_NOT_PERFORMED = {
    "skipped": True,
    "reason": "public conversion performs bounded serialized-data readback; no native execution",
}
STAGES = (
    "skeletons",
    "meshes",
    "models",
    "materials",
    "drawables",
    "collision",
    "physics",
    "fragment",
    "resources",
    "references",
)


def canonical(value):
    return (json.dumps(value, sort_keys=True, indent=2, allow_nan=False) + "\n").encode()


def digest(data):
    return hashlib.sha256(data).hexdigest()


def tool_hashes():
    modules = (
        native_materials,
        native_models,
        native_collision,
        native_collision_ownership,
        native_drawable_geometry,
        native_drawables,
        native_fragment,
        native_mesh,
        native_physics,
        native_resource_builder,
        native_skeleton,
        native_texture_references,
        native_vehicle_resource,
        pc_fragment_children,
        shader_constant_defaults,
        shader_database,
        shader_texture_policies,
        vehicle_material_checks,
        vehicle_templates,
    )
    return (
        pose_runner.tool_hashes()
        | {
            module.__name__.removeprefix("gtavmenu_tools.resources."): sha256_file(Path(module.__file__))
            for module in modules
        }
        | {"vehicleConverter": sha256_file(Path(__file__))}
    )


def template_references(args, templates, main):
    paths = [main, *(getattr(args, "shader_reference", None) or [templates / cache for cache in REFERENCE_CACHES[1:]])]
    seen = set()
    result = []
    for path in paths:
        cache = "corpus/" + path.name
        if cache not in REFERENCE_CACHES or cache in seen:
            raise AssetError("native shader reference is duplicated or outside the reviewed vehicle corpus")
        seen.add(cache)
        result.append((path, vehicle_templates.verified_input(path, cache)))
    if not set(REFERENCE_CACHES[:3]) <= seen:
        raise AssetError("materials requires the pinned primary vehicle shader corpus")
    return result


RESOURCE_READBACKS_NOT_EXECUTED = (
    "boneBindings",
    "bindPose",
    "collisionVertices",
    "collisionMaterials",
    "collisionTopology",
    "collisionCentroid",
    "collisionLoading",
    "bufferLoading",
    "collisionOwnership",
    "vertexLoading",
    "indexLoading",
)


@dataclass(frozen=True)
class _Stages:
    """The components a run builds: the requested stage and every stage before it."""

    meshes: bool
    models: bool
    materials: bool
    drawables: bool
    collision: bool
    physics: bool
    fragment: bool
    resources: bool
    references: bool


@dataclass(frozen=True)
class _Contracts:
    """The contract sections the steps read, from the two content-pinned contract files."""

    formats: dict
    public: dict
    native_formats: dict
    skeleton: dict
    transform: dict
    children: dict
    child_inputs: dict
    geometry: dict
    native_skeleton: dict
    mesh: dict
    native_mesh: dict
    model: dict
    material: dict
    native_material: dict
    drawable: dict
    collision: dict
    physics: dict
    native_physics: dict
    fragment: dict
    resource: dict
    native_resource: dict
    reference: dict
    native_reference: dict


@dataclass(frozen=True)
class _Run:
    """What the steps read: the stages, contracts, checked inputs, the native template and the PC source."""

    args: argparse.Namespace
    include: _Stages
    tools: dict
    contracts: _Contracts
    templates: Path
    native_path: Path
    accepted: dict
    input_paths: dict
    identities: dict
    pc: dict
    skeletons: dict
    budget: Budget
    source: dict
    materials: dict
    base: int
    header: dict
    payload: bytes
    expected: dict
    retail_skeleton: dict
    retail_pose: dict


@dataclass(frozen=True)
class _TemplateChecks:
    """What the retail templates gave: the mesh and model checks, the shader schemas and the readbacks."""

    mesh_reference: dict | None
    model_reference: dict
    material_bank: dict
    readbacks: list
    shader_database: dict | None


@dataclass
class _Resource:
    """One source resource while its components are built; each step adds its component and readback."""

    skeleton: dict
    pose: dict
    stem: str
    semantics: dict
    skeleton_part: tuple
    skeleton_name: str
    skeleton_placement_name: str
    restored_pose: dict
    displacement: int
    row: dict | None = None
    source_header: dict | None = None
    source_payload: bytes | None = None
    children: dict | None = None
    child_name: str | None = None
    groups: list | None = None
    graphics_base: int | None = None
    mesh: tuple | None = None
    mesh_check: dict | None = None
    models: tuple | None = None
    model_check: dict | None = None
    materials: tuple | None = None
    material_check: dict | None = None
    drawables: tuple | None = None
    collision: tuple | None = None
    collision_check: dict | None = None
    drawable_check: dict | None = None
    physics: tuple | None = None
    physics_check: dict | None = None
    fragment: tuple | None = None
    fragment_check: dict | None = None
    reference_check: dict | None = None

    @property
    def source_system(self):
        """The system pages of the source resource."""
        return self.source_payload[: self.source_header["systemBytes"]]


def _aligned_size(data):
    """The length of data rounded up to 16 bytes: where a relocated copy is placed."""
    return len(data) + 15 & -16


def _stages(args):
    """The stages to build, refusing an unknown stage."""
    stage = getattr(args, "stage", "references")
    if stage not in STAGES:
        raise AssetError("unsupported vehicle conversion stage")
    rank = STAGES.index(stage)
    return _Stages(**{name: rank >= STAGES.index(name) for name in STAGES[1:]})


def _load_contracts():
    """Load the vehicle and drawable contracts and pick the sections the steps read."""
    formats, public = vehicle_contracts.load(), drawable_contracts.load()
    pc_formats, native_formats = formats["pc"], formats["native"]
    return _Contracts(
        formats=formats,
        public=public,
        native_formats=native_formats,
        skeleton=pc_formats["skeleton"],
        transform=pc_formats["transform"],
        children=pc_formats["children"],
        child_inputs={
            "geometry": public["geometry"],
            "mesh": public["pcMesh"],
            "skeleton": pc_formats["skeleton"],
            "skinning": pc_formats["skinning"],
        },
        geometry=native_formats["geometry"],
        native_skeleton=native_formats["skeleton"],
        mesh=public["mesh"],
        native_mesh=native_formats["mesh"],
        model=public["model"],
        material=public["shader"],
        native_material=native_formats["material"],
        drawable=pc_formats["drawable"],
        collision=pc_formats["collision"],
        physics=pc_formats["physics"],
        native_physics=native_formats["physics"],
        fragment=pc_formats["fragment"],
        resource=pc_formats["resource"],
        native_resource=native_formats["resource"],
        reference=pc_formats["textureReference"],
        native_reference=native_formats["textureReference"],
    )


def _check_target(args, formats):
    """Refuse a target manifest that is not the reviewed build."""
    target_blob = read_file(args.target, Budget(Limits()))
    vehicle_contracts.check_target(json.loads(target_blob), formats)


def _observe_template(args):
    """Observe the native fragment template; return the templates folder, its path, observation and input identities."""
    templates = getattr(args, "templates", None) or build_dir(ROOT) / "retail-templates"
    native_path = getattr(args, "native_reference", None) or templates / REFERENCE_CACHES[0]
    accepted = vehicle_templates.geometry_observation(native_path)
    input_paths = {"target": args.target, "nativeFragment": native_path}
    identities = {name: sha256_file(path) for name, path in input_paths.items()}
    if identities["nativeFragment"] != accepted["sources"]["nativeFragment"]:
        raise AssetError("native fragment changed during template observation")
    return templates, native_path, accepted, input_paths, identities


def _open_pc_source(args):
    """Reproduce the PC skeleton evidence, then recheck the PC source and its material report against it."""
    pc = pose_runner.inspect(args)
    skeletons = pc["freshSkinningEvidence"]["freshSkeletonEvidence"]
    budget = Budget(Limits())
    source = material_runner.open_pc_source(args, budget)
    if not material_runner.source_matches_report(source, pc["sources"]):
        raise AssetError("child fixture changed after skeleton reproduction")
    material_report_blob = read_file(args.material_report, budget)
    if digest(material_report_blob) != pc["sources"]["materialReportSha256"]:
        raise AssetError("child material evidence changed after skeleton reproduction")
    materials = {row["member"]: row for row in json.loads(material_report_blob)["resources"]}
    return pc, skeletons, budget, source, materials


def _read_retail_reference(native_path, identities, accepted, contracts):
    """Decode the native template and read its retail skeleton under the shared layout and pose checks."""
    base = accepted["freshFragmentEvidence"]["contract"]["rootPlacement"]["sourceBase"]
    reference_blob = vehicle_templates.verified_input(native_path, REFERENCE_CACHES[0])
    if digest(reference_blob) != identities["nativeFragment"]:
        raise AssetError("native reference changed during component conversion")
    header, payload = decode_resource(reference_blob, 32 * 1024 * 1024)
    expected = accepted["freshFragmentEvidence"]["nativeReference"]
    if header != expected["header"] or digest(payload) != expected["payloadSha256"]:
        raise AssetError("native reference decoding differs from fresh observation")
    at = expected["observation"]["drawableSystemOffset"] + contracts.native_skeleton["drawableSkeletonOffset"]
    root = struct.unpack_from("<Q", payload, at)[0] - base
    retail_skeleton, retail_pose = native_skeleton.reference_read(
        payload[: header["systemBytes"]], root, base, contracts.skeleton, contracts.transform
    )
    if retail_skeleton["rejections"] or retail_pose["rejections"]:
        raise AssetError("native retail skeleton fails the shared layout/pose checks")
    return base, header, payload, expected, retail_skeleton, retail_pose


def _open_run(args):
    """Check the stage, target, native template, PC source and retail skeleton, in that order."""
    include = _stages(args)
    tools = tool_hashes()
    contracts = _load_contracts()
    _check_target(args, contracts.formats)
    templates, native_path, accepted, input_paths, identities = _observe_template(args)
    pc, skeletons, budget, source, materials = _open_pc_source(args)
    base, header, payload, expected, retail_skeleton, retail_pose = _read_retail_reference(
        native_path, identities, accepted, contracts
    )
    return _Run(
        args=args,
        include=include,
        tools=tools,
        contracts=contracts,
        templates=templates,
        native_path=native_path,
        accepted=accepted,
        input_paths=input_paths,
        identities=identities,
        pc=pc,
        skeletons=skeletons,
        budget=budget,
        source=source,
        materials=materials,
        base=base,
        header=header,
        payload=payload,
        expected=expected,
        retail_skeleton=retail_skeleton,
        retail_pose=retail_pose,
    )


def _verify_mesh(contracts, data, graph, graphics_base):
    """Read the meshes of a component graph back with the native mesh reader."""
    return native_mesh.verify(
        data, graph, contracts.mesh, contracts.native_mesh["buffers"], contracts.native_mesh["formats"], graphics_base
    )


def _count_template_models(run, observation, counts):
    """Read every template model with the full model reader and add its bounds and geometries to the counts."""
    base = run.base
    for slot in observation["slots"]:
        for model in slot["models"]:
            decoded = native_models.read(
                run.payload[: run.header["systemBytes"]], base, model["systemOffset"], run.contracts.model
            )
            if decoded["geometryPointers"] != [base + g["systemOffset"] for g in model["geometries"]]:
                raise AssetError("native full model reader differs from template geometry links")
            counts["modelCount"] += 1
            counts["boundsCount"] += len(decoded["bounds"])
            counts["geometryCount"] += len(decoded["geometryPointers"])


def _template_geometry(run):
    """Check the template's geometry and meshes, and its models with that stage; return the mesh and model checks."""
    model_reference = {"modelCount": 0, "boundsCount": 0, "geometryCount": 0, "nativeCodeExecuted": False}
    if not run.include.meshes:
        return None, model_reference
    contracts, header, payload, expected = run.contracts, run.header, run.payload, run.expected
    observation = native_drawable_geometry.read_geometry(
        payload[: header["systemBytes"]],
        run.base,
        expected["observation"]["drawableSystemOffset"],
        expected["observation"] | {"drawableObservationBytes": contracts.public["geometry"]["fragmentDrawableBytes"]},
        contracts.geometry,
    )
    leaves = [g for slot in observation["slots"] for model in slot["models"] for g in model["geometries"]]
    mesh_reference = native_mesh.retail_check(
        payload[: header["systemBytes"]],
        payload[header["systemBytes"] :],
        run.accepted["freshFragmentEvidence"]["pages"]["sourceBases"],
        leaves,
        contracts.mesh,
        contracts.native_mesh,
    )
    if run.include.models:
        _count_template_models(run, observation, model_reference)
    return mesh_reference, model_reference


def _template_components(run, raw, system, drawable_at):
    """Read one shader template's drawable, collision, physics, fragment and resource for the included stages."""
    contracts, include, base = run.contracts, run.include, run.base
    check = {}
    if include.drawables:
        check["drawable"] = native_drawables.semantics(
            native_drawables.read(system, base, drawable_at, contracts.drawable)
        )
    if include.collision:
        roots = native_collision.roots(system, base, {"externalCollisionLinks": []}, contracts.collision)
        check["collision"] = native_collision.semantics(native_collision.read(system, base, roots, contracts.collision))
    if include.physics:
        check["physics"] = native_physics.semantics(
            native_physics.read(
                system, base, native_physics.root_pointer(system, base, contracts.physics), contracts.physics
            )
        )
    if include.fragment:
        check["fragment"] = native_fragment.semantics(native_fragment.read(system, base, 0, contracts.fragment))
    if include.resources:
        check["resource"] = native_vehicle_resource.reference_check(raw, contracts.resource, contracts.native_resource)
        check["ownership"] = native_collision_ownership.reference_check(
            system, base, contracts.collision, contracts.physics, contracts.drawable
        )
    return check


def _template_readback(run, raw, identity):
    """Decode one shader template and read its components and shader group; return the shader rows and readback."""
    contracts, base = run.contracts, run.base
    rh, rp = decode_resource(raw, 32 * 1024 * 1024)
    if rh["version"] != run.header["version"]:
        raise AssetError("native shader reference resource version differs")
    contract = run.accepted["freshFragmentEvidence"]["contract"]
    offset = contract["rootPlacement"]["sourceOffset"] + contract["link"]["drawableOffset"]
    drawable_at = struct.unpack_from("<Q", rp, offset)[0] - base
    group_slot = drawable_at + contracts.native_material["drawableShaderGroupOffset"]
    if drawable_at < 0 or group_slot + 8 > rh["systemBytes"]:
        raise AssetError("native shader reference drawable pointer exceeds system storage")
    group_at = struct.unpack_from("<Q", rp, group_slot)[0] - base
    system = rp[: rh["systemBytes"]]
    check = {"resourceSha256": identity} | _template_components(run, raw, system, drawable_at)
    rows = native_materials.read_group(system, base, group_at, contracts.material)
    if run.include.references:
        pointers = [p for row in rows for p in row["texturePointers"] if p]
        check["textureReferences"] = native_texture_references.native_read(
            system, base, pointers, contracts.reference, contracts.native_reference
        )
    return rows, check


def _shader_bank(run, references, supplementary):
    """Keep the template shader schemas the source uses, and narrow the material contract's mappings to them."""
    material_contract = run.contracts.material
    material_bank = native_materials.schema_bank(references, frozenset(supplementary))
    wanted = {str(int(s["nameHash"], 0)) for resource in run.materials.values() for s in resource["shaders"]}
    if not wanted <= material_bank.keys():
        missing = ", ".join(f"0x{int(k):08x}" for k in sorted(wanted - material_bank.keys(), key=int))
        raise AssetError(f"native shader corpus does not cover every source shader type (name hashes {missing})")
    material_bank = {k: material_bank[k] for k in sorted(wanted)}
    material_contract["mappings"] = {k: material_contract["mappings"][k] for k in sorted(wanted)}
    return material_bank


def _shader_database(run, material_bank):
    """Load the shader database and attach its constant defaults and texture policies to the shader bank."""
    contracts, templates = run.contracts, run.templates
    observations = shader_database.load(templates, contracts.material, contracts.native_formats["shaderDatabase"])
    shader_constant_defaults.attach(
        templates, observations, material_bank, contracts.material, contracts.native_formats["constantDefaults"]
    )
    shader_texture_policies.attach(
        templates, observations, material_bank, contracts.material, contracts.native_formats["texturePolicies"]
    )
    return observations


def _template_materials(run):
    """Read every shader template; return the shader bank, the template readbacks and the database observations."""
    if not run.include.materials:
        return {}, [], None
    contracts = run.contracts
    if (
        contracts.native_material["drawableShaderGroupOffset"]
        != contracts.public["geometry"]["drawable"]["fields"]["ShaderGroupPointer"]["offset"]
    ):
        raise AssetError("native material group root disagrees with public drawable")
    references, supplementary, readbacks = [], set(), []
    for path, raw in template_references(run.args, run.templates, run.native_path):
        identity = digest(raw)
        run.input_paths["nativeShader-" + identity] = path
        run.identities["nativeShader-" + identity] = identity
        if "corpus/" + path.name in REFERENCE_CACHES[3:]:
            supplementary.add(identity)
        rows, check = _template_readback(run, raw, identity)
        references.append((identity, rows))
        readbacks.append(check)
    material_bank = _shader_bank(run, references, supplementary)
    observations = _shader_database(run, material_bank) if run.include.references else None
    return material_bank, readbacks, observations


def _template_checks(run):
    """Check the retail templates: geometry, meshes and models, then the shader templates."""
    mesh_reference, model_reference = _template_geometry(run)
    material_bank, readbacks, observations = _template_materials(run)
    return _TemplateChecks(mesh_reference, model_reference, material_bank, readbacks, observations)


def _skeleton_component(run, skeleton, pose, files):
    """Write one skeleton, read it back in place and relocated, and add its two files."""
    contracts, base = run.contracts, run.base
    sc, tc = contracts.skeleton, contracts.transform
    if skeleton["member"] != pose["member"]:
        raise AssetError("skeleton/pose member order differs")
    blob, placement = native_skeleton.build(skeleton, pose, sc, base)
    restored, restored_pose = native_skeleton.reference_read(blob, placement["rootOffset"], base, sc, tc)
    semantics = native_skeleton.semantics(skeleton, pose)
    if restored_pose["rejections"] or canonical(native_skeleton.semantics(restored, restored_pose)) != canonical(
        semantics
    ):
        raise AssetError("written skeleton differs from source under the reference reader")
    displacement = _aligned_size(blob)
    moved = native_resource_builder.relocate(blob, placement, base + displacement)
    relocated, relocated_pose = native_skeleton.reference_read(
        bytes(displacement) + moved, displacement + placement["rootOffset"], base, sc, tc
    )
    if relocated_pose["rejections"] or canonical(native_skeleton.semantics(relocated, relocated_pose)) != canonical(
        semantics
    ):
        raise AssetError("relocated skeleton differs from source under the reference reader")
    stem = Path(skeleton["member"].split("!/")[-1]).stem
    binary_name, placement_name = (f"{stem}.skeleton.bin", f"{stem}.skeleton.placement.json")
    if binary_name in files or not stem or Path(stem).name != stem:
        raise AssetError("skeleton output member name is unsafe or collides")
    files[binary_name], files[placement_name] = (blob, canonical(placement))
    return _Resource(
        skeleton=skeleton,
        pose=pose,
        stem=stem,
        semantics=semantics,
        skeleton_part=(blob, placement),
        skeleton_name=binary_name,
        skeleton_placement_name=placement_name,
        restored_pose=restored_pose,
        displacement=displacement,
    )


def _child_component(run, item, files):
    """Recheck the source resource bytes, then find its fragment children and add their file."""
    skeleton, budget = item.skeleton, run.budget
    original_blob = material_runner.source_resource(run.source, skeleton["member"], budget, ".yft")
    source_header, source_payload = decode_resource(original_blob, budget.limits.max_file_bytes)
    if digest(original_blob) != skeleton["resourceSha256"] or digest(source_payload) != skeleton["payloadSha256"]:
        raise AssetError("child source bytes differ from skeleton input")
    children = pc_fragment_children.inspect(
        source_payload,
        source_header,
        run.materials[skeleton["member"]],
        skeleton,
        run.contracts.child_inputs,
        run.contracts.children,
        budget.limits,
    )
    children["skeletonComponent"] = item.skeleton_name
    child_name = f"{item.stem}.children.json"
    files[child_name] = canonical(children)
    item.source_header, item.source_payload = source_header, source_payload
    item.children, item.child_name = children, child_name


def _resource_row(item):
    """The resource's manifest row with its skeleton and children; later steps add their components."""
    skeleton, pose, placement = item.skeleton, item.pose, item.skeleton_part[1]
    return {
        "member": skeleton["member"],
        "resourceSha256": skeleton["resourceSha256"],
        "payloadSha256": skeleton["payloadSha256"],
        "component": item.skeleton_name,
        "placement": item.skeleton_placement_name,
        "boneCount": len(skeleton["bones"]),
        "tagNodeCount": len(skeleton["tagNodes"]),
        "pointerSlotCount": len(placement["pointerSlots"]),
        "matrixCount": len(pose["bones"]) * 2,
        "semanticSha256": digest(canonical(item.semantics)),
        "preservedSourceHashFields": {
            name: skeleton["header"][name] for name in ("Unknown_50h", "Unknown_54h", "Unknown_58h")
        },
        "maximumInverseBindAbsoluteError": item.restored_pose["maximumInverseBindAbsoluteError"],
        "compositionDisplacement": item.displacement,
        "children": item.child_name,
        "childCoverage": item.children["summary"],
    }


def _mesh_component(run, item, resource_index, files):
    """Write the main and child meshes, check a relocated copy reads back the same, and add their files."""
    contracts, base, stem = run.contracts, run.base, item.stem
    mesh_evidence = run.skeletons["freshMeshEvidence"]
    main_mesh = mesh_evidence["resources"][resource_index]
    main_geometry = mesh_evidence["freshGeometryBindings"]["resources"][resource_index]
    if any(r["member"] != item.skeleton["member"] for r in (main_mesh, main_geometry)):
        raise AssetError("mesh input resource order differs")
    groups = [{"owner": {"kind": "main"}, "mesh": main_mesh, "geometry": main_geometry}]
    groups += [
        {
            "owner": {"kind": "physics-child", "sourceDrawablePointer": row["pointer"]},
            "mesh": row["mesh"],
            "geometry": row["geometry"],
        }
        for row in item.children["drawables"]
    ]
    mesh_blob, mesh_placement = native_mesh.build(item.source_payload, groups, contracts.mesh, base)
    graphics_base = run.accepted["freshFragmentEvidence"]["pages"]["sourceBases"][1]
    verified = _verify_mesh(contracts, mesh_blob, mesh_placement, graphics_base)
    mesh_displacement = _aligned_size(mesh_blob)
    moved = native_resource_builder.relocate(mesh_blob, mesh_placement, base + mesh_displacement)
    shifted = mesh_placement | {
        "geometries": [
            row | {"systemOffset": row["systemOffset"] + mesh_displacement} for row in mesh_placement["geometries"]
        ]
    }
    moved_check = _verify_mesh(contracts, bytes(mesh_displacement) + moved, shifted, graphics_base)
    if moved_check != verified:
        raise AssetError("mesh composition readback differs")
    mesh_name, fixups_name = (f"{stem}.meshes.bin", f"{stem}.meshes.placement.json")
    files[mesh_name], files[fixups_name] = (mesh_blob, canonical(mesh_placement))
    item.row["mesh"] = {
        "component": mesh_name,
        "placement": fixups_name,
        "verification": verified,
        "compositionDisplacement": mesh_displacement,
        "mainGeometryOccurrences": len(main_mesh["geometries"]),
        "childGeometryOccurrences": item.children["summary"]["geometryOccurrences"],
    }
    item.groups, item.graphics_base = groups, graphics_base
    item.mesh, item.mesh_check = (mesh_blob, mesh_placement), verified


def _model_component(run, item, files):
    """Write the models over the meshes, check the meshes still read back in place and relocated, and add the files."""
    contracts, base, stem = run.contracts, run.base, item.stem
    pc_base = pc_fragment_children.geometry.SYSTEM_BASE
    mesh_blob, mesh_placement = item.mesh
    model_blob, model_placement = native_models.build(
        item.source_payload, item.groups, mesh_blob, mesh_placement, contracts.model, pc_base
    )
    model_check = native_models.verify(model_blob, model_placement, contracts.model)
    mesh_check = _verify_mesh(contracts, model_blob, model_placement, item.graphics_base)
    if mesh_check != item.mesh_check:
        raise AssetError("model composition changed mesh contents")
    model_displacement = _aligned_size(model_blob)
    shifted = model_placement | {
        key: [row | {"systemOffset": row["systemOffset"] + model_displacement} for row in model_placement[key]]
        for key in ("models", "geometries")
    }
    moved = bytes(model_displacement) + native_resource_builder.relocate(
        model_blob, model_placement, base + model_displacement
    )
    if (
        native_models.verify(moved, shifted, contracts.model) != model_check
        or _verify_mesh(contracts, moved, shifted, item.graphics_base) != item.mesh_check
    ):
        raise AssetError("relocated model/mesh composition changed relationships")
    model_name, model_fixups = (f"{stem}.models.bin", f"{stem}.models.placement.json")
    files[model_name], files[model_fixups] = (model_blob, canonical(model_placement))
    item.row["models"] = {
        "component": model_name,
        "placement": model_fixups,
        "verification": model_check,
        "compositionDisplacement": model_displacement,
    }
    item.models, item.model_check = (model_blob, model_placement), model_check


def _material_component(run, item, material_bank, files):
    """Write the shader group, check a relocated copy keeps its fields and texture links, and add its files."""
    contracts, base, stem = run.contracts, run.base, item.stem
    material_blob, material_placement = native_materials.build(
        item.source_payload, run.materials[item.skeleton["member"]], material_bank, contracts.material, base
    )
    material_check = native_materials.verify(material_blob, material_placement, material_bank, contracts.material)
    displacement = _aligned_size(material_blob)
    shifted = material_placement | {
        "rootOffset": material_placement["rootOffset"] + displacement,
        "shaders": [r | {"systemOffset": r["systemOffset"] + displacement} for r in material_placement["shaders"]],
        "externalTextureLinks": [
            r | {"offset": r["offset"] + displacement} for r in material_placement["externalTextureLinks"]
        ],
    }
    moved = bytes(displacement) + native_resource_builder.relocate(
        material_blob, material_placement, base + displacement
    )
    if native_materials.verify(moved, shifted, material_bank, contracts.material) != material_check:
        raise AssetError("material relocation changed fields or symbolic links")
    material_name, material_fixups = (f"{stem}.materials.bin", f"{stem}.materials.placement.json")
    files[material_name], files[material_fixups] = (material_blob, canonical(material_placement))
    item.row["materials"] = {
        "component": material_name,
        "placement": material_fixups,
        "verification": material_check,
        "compositionDisplacement": displacement,
    }
    item.materials, item.material_check = (material_blob, material_placement), material_check


def _check_drawable_imports(run, item, material_bank, data, graph):
    """Refuse a drawable graph whose skeleton, models, meshes or materials no longer read back as imported."""
    contracts = run.contracts
    model_view = native_drawables.component_view(graph, "models", item.models[1])
    material_view = native_drawables.component_view(graph, "materials", item.materials[1])
    skeleton_view = native_drawables.component_view(graph, "skeleton", item.skeleton_part[1])
    restored, restored_pose = native_skeleton.reference_read(
        data, skeleton_view["rootOffset"], run.base, contracts.skeleton, contracts.transform
    )
    if (
        restored_pose["rejections"]
        or graph["externalTextureLinks"] != material_view["externalTextureLinks"]
        or native_skeleton.semantics(restored, restored_pose) != item.semantics
        or (native_models.verify(data, model_view, contracts.model) != item.model_check)
        or (_verify_mesh(contracts, data, model_view, item.graphics_base) != item.mesh_check)
        or (native_materials.verify(data, material_view, material_bank, contracts.material) != item.material_check)
    ):
        raise AssetError("drawable composition changed an imported component")


def _drawable_component(run, item, material_bank, files):
    """Compose the drawable from the skeleton, models and materials, check it in place and relocated, add its files."""
    contracts, base, skeleton = run.contracts, run.base, item.skeleton
    components = {"skeleton": item.skeleton_part, "models": item.models, "materials": item.materials}
    drawable_blob, drawable_placement = native_drawables.build(
        item.source_system,
        pc_fragment_children.geometry.SYSTEM_BASE,
        run.materials[skeleton["member"]],
        item.children,
        components,
        contracts.drawable,
        {row["Tag"] for row in skeleton["bones"]},
    )
    drawable_check = native_drawables.verify(drawable_blob, drawable_placement, contracts.drawable)
    displacement = _aligned_size(drawable_blob)
    moved = bytes(displacement) + native_resource_builder.relocate(
        drawable_blob, drawable_placement, base + displacement
    )
    for data, graph in (
        (drawable_blob, drawable_placement),
        (moved, native_drawables.shifted(drawable_placement, displacement)),
    ):
        if native_drawables.verify(data, graph, contracts.drawable) != drawable_check:
            raise AssetError("drawable composition changed fields or relationships")
        _check_drawable_imports(run, item, material_bank, data, graph)
    name, fixups = (f"{item.stem}.drawables.bin", f"{item.stem}.drawables.placement.json")
    files[name], files[fixups] = (drawable_blob, canonical(drawable_placement))
    item.row["drawables"] = {
        "component": name,
        "placement": fixups,
        "verification": drawable_check,
        "compositionDisplacement": displacement,
    }
    item.drawables = (drawable_blob, drawable_placement)


def _collision_component(run, item, files):
    """Write the bounds, compose them with the drawable, check the relocated graph, and add the four files."""
    contracts, base, stem = run.contracts, run.base, item.stem
    pc_base = pc_fragment_children.geometry.SYSTEM_BASE
    drawable_blob, drawable_placement = item.drawables
    roots = native_collision.roots(item.source_system, pc_base, drawable_placement, contracts.collision)
    bounds_blob, bounds_placement = native_collision.build(
        item.source_system, pc_base, roots, contracts.collision, base
    )
    collision_blob, collision_placement = native_collision.compose(
        drawable_blob, drawable_placement, bounds_blob, bounds_placement
    )
    collision_check = native_collision.verify(collision_blob, collision_placement["collision"], contracts.collision)
    draw_check = native_drawables.verify(collision_blob, collision_placement, contracts.drawable)
    displacement = _aligned_size(collision_blob)
    moved = bytes(displacement) + native_resource_builder.relocate(
        collision_blob, collision_placement, base + displacement
    )
    shifted = native_drawables.shifted(collision_placement, displacement)
    if (
        native_drawables.verify(moved, shifted, contracts.drawable) != draw_check
        or native_collision.verify(
            moved, native_collision.shifted(collision_placement["collision"], displacement), contracts.collision
        )
        != collision_check
    ):
        raise AssetError("collision/drawable relocated graph differs")
    bname, bfix = (f"{stem}.bounds.bin", f"{stem}.bounds.placement.json")
    name, fixups = (f"{stem}.collision.bin", f"{stem}.collision.placement.json")
    files.update(
        {
            bname: bounds_blob,
            bfix: canonical(bounds_placement),
            name: collision_blob,
            fixups: canonical(collision_placement),
        }
    )
    item.row["collision"] = {
        "component": name,
        "placement": fixups,
        "boundsComponent": bname,
        "boundsPlacement": bfix,
        "verification": collision_check,
        "drawableVerification": draw_check,
        "compositionDisplacement": displacement,
    }
    item.collision, item.collision_check = (collision_blob, collision_placement), collision_check
    item.drawable_check = draw_check


def _physics_component(run, item, files):
    """Write the physics over the collision graph, check it in place and relocated, and add its files."""
    contracts, base = run.contracts, run.base
    pc_base = pc_fragment_children.geometry.SYSTEM_BASE
    collision_blob, collision_placement = item.collision
    physics_blob, physics_placement = native_physics.build(
        item.source_system,
        pc_base,
        collision_blob,
        collision_placement,
        contracts.physics,
        contracts.native_physics.get("groupHierarchy"),
    )
    physics_check = native_physics.verify(physics_blob, physics_placement["physics"], contracts.physics)
    displacement = _aligned_size(physics_blob)
    moved = bytes(displacement) + native_resource_builder.relocate(physics_blob, physics_placement, base + displacement)
    for data, delta in ((physics_blob, 0), (moved, displacement)):
        if (
            native_physics.verify(data, native_physics.shifted(physics_placement["physics"], delta), contracts.physics)
            != physics_check
            or native_collision.verify(
                data, native_collision.shifted(physics_placement["collision"], delta), contracts.collision
            )
            != item.collision_check
            or native_drawables.verify(data, native_drawables.shifted(physics_placement, delta), contracts.drawable)
            != item.drawable_check
        ):
            raise AssetError("physics composition/relocation changed component relationships")
    name, fixups = (f"{item.stem}.physics.bin", f"{item.stem}.physics.placement.json")
    files.update({name: physics_blob, fixups: canonical(physics_placement)})
    item.row["physics"] = {
        "component": name,
        "placement": fixups,
        "verification": physics_check,
        "compositionDisplacement": displacement,
    }
    if "groupHierarchy" in contracts.native_physics and physics_placement["physics"]["rootOffset"] is not None:
        native_physics.read(physics_blob, base, base + physics_placement["physics"]["rootOffset"], contracts.physics)
        native_fragment.read(item.source_system, pc_base, 0, contracts.fragment)["glass"]
        item.row["physics"]["hierarchyChecks"] = dict(NATIVE_EXECUTION_NOT_PERFORMED)
    item.physics, item.physics_check = (physics_blob, physics_placement), physics_check


def _fragment_component(run, item, files):
    """Write the fragment over the physics graph, check it in place and relocated, and add its files."""
    contracts, base = run.contracts, run.base
    physics_blob, physics_placement = item.physics
    fragment_blob, fragment_placement = native_fragment.build(
        item.source_system,
        pc_fragment_children.geometry.SYSTEM_BASE,
        physics_blob,
        physics_placement,
        contracts.fragment,
    )
    fragment_check = native_fragment.verify(fragment_blob, fragment_placement["fragment"], contracts.fragment)
    if fragment_check["boneMatrices"] != len(item.skeleton["bones"]):
        raise AssetError("fragment bone transforms differ from skeleton bone count")
    displacement = _aligned_size(fragment_blob)
    moved = bytes(displacement) + native_resource_builder.relocate(
        fragment_blob, fragment_placement, base + displacement
    )
    for data, delta in ((fragment_blob, 0), (moved, displacement)):
        if (
            native_fragment.verify(
                data, native_fragment.shifted(fragment_placement["fragment"], delta), contracts.fragment
            )
            != fragment_check
            or native_physics.verify(
                data, native_physics.shifted(fragment_placement["physics"], delta), contracts.physics
            )
            != item.physics_check
            or native_collision.verify(
                data, native_collision.shifted(fragment_placement["collision"], delta), contracts.collision
            )
            != item.collision_check
            or (
                native_drawables.verify(data, native_drawables.shifted(fragment_placement, delta), contracts.drawable)
                != item.drawable_check
            )
        ):
            raise AssetError("fragment composition/relocation changed component relationships")
    name, fixups = (f"{item.stem}.fragment.bin", f"{item.stem}.fragment.placement.json")
    files.update({name: fragment_blob, fixups: canonical(fragment_placement)})
    item.row["fragment"] = {
        "component": name,
        "placement": fixups,
        "verification": fragment_check,
        "compositionDisplacement": displacement,
    }
    item.fragment, item.fragment_check = (fragment_blob, fragment_placement), fragment_check


def _texture_reference_component(run, item, files):
    """Write the serialized texture references into the fragment, which the resource envelope then wraps."""
    contracts = run.contracts
    fragment_blob, fragment_placement = item.fragment
    fragment_blob, fragment_placement = native_texture_references.build(
        fragment_blob,
        fragment_placement,
        item.source_system,
        pc_fragment_children.geometry.SYSTEM_BASE,
        run.materials[item.skeleton["member"]],
        contracts.reference,
        contracts.native_reference,
    )
    reference_check = native_texture_references.verify(
        fragment_blob, fragment_placement, contracts.reference, contracts.native_reference
    )
    name, fixups = (f"{item.stem}.references.bin", f"{item.stem}.references.placement.json")
    files.update({name: fragment_blob, fixups: canonical(fragment_placement)})
    item.row["textureReferences"] = {"component": name, "placement": fixups, "verification": reference_check}
    item.fragment, item.reference_check = (fragment_blob, fragment_placement), reference_check


def _resource_envelope(run, item, files):
    """Wrap the fragment in a partial resource envelope, check its typed readback, and add its files."""
    contracts = run.contracts
    fragment_blob, fragment_placement = item.fragment
    envelope, graph = native_vehicle_resource.build(
        fragment_blob,
        fragment_placement,
        contracts.resource,
        contracts.native_resource,
        multi_page=getattr(run.args, "multi_page", False),
    )
    graph = json.loads(canonical(graph))
    system, check = native_vehicle_resource.readback(envelope, graph, contracts.native_resource)
    for key in RESOURCE_READBACKS_NOT_EXECUTED:
        item.row[key] = dict(NATIVE_EXECUTION_NOT_PERFORMED)
    if (
        run.include.references
        and native_texture_references.verify(system, graph, contracts.reference, contracts.native_reference)
        != item.reference_check
    ):
        raise AssetError("resource envelope changed serialized texture references")
    if (
        native_fragment.verify(system, graph["fragment"], contracts.fragment) != item.fragment_check
        or native_physics.verify(system, graph["physics"], contracts.physics) != item.physics_check
        or native_collision.verify(system, graph["collision"], contracts.collision) != item.collision_check
        or (native_drawables.verify(system, graph, contracts.drawable) != item.drawable_check)
    ):
        raise AssetError("resource envelope changed typed graph relationships")
    flags = graph["vehicleResource"]["flags"]
    flags_key = ":".join(hex(f) for f in flags)
    name, fixups = (f"{item.stem}.partial.pft", f"{item.stem}.resource.placement.json")
    files.update({name: envelope, fixups: canonical(graph)})
    item.row["resource"] = {
        "component": name,
        "placement": fixups,
        "verification": check,
        "numericCheckKey": flags_key,
        "partialResource": True,
    }


def _check_inputs_unchanged(run):
    """Refuse when the PC source, a conversion tool or a template input changed during the run."""
    material_runner.verify_pc_source(run.source)
    if tool_hashes() != run.tools or any(
        sha256_file(path) != run.identities[name] for name, path in run.input_paths.items()
    ):
        raise AssetError("component tool or template input changed during conversion")


def _manifest(run, templates, resources, files):
    """The components manifest: sources, tools, every contract, the template checks, rows and file hashes."""
    contracts, include = run.contracts, run.include
    return {
        "schemaVersion": 2,
        "kind": (
            "gtavmenu-native-vehicle-partial-resources" if include.resources else "gtavmenu-native-vehicle-components"
        ),
        "targetId": TARGET_ID,
        "sources": run.identities | run.pc["sources"],
        "tools": run.tools,
        "nativeContract": contracts.native_skeleton,
        "childContract": contracts.children,
        "meshContract": contracts.mesh,
        "nativeMeshContract": contracts.native_mesh,
        "meshReferenceCheck": templates.mesh_reference,
        "modelContract": contracts.model,
        "modelReferenceCheck": templates.model_reference,
        "materialContract": contracts.material,
        "nativeMaterialContract": contracts.native_material,
        "materialSchemas": templates.material_bank,
        "drawableContract": contracts.drawable,
        "collisionContract": contracts.collision,
        "physicsContract": contracts.physics,
        "nativePhysicsContract": contracts.native_physics,
        "fragmentContract": contracts.fragment,
        "resourceContract": contracts.resource,
        "nativeResourceContract": contracts.native_resource,
        "textureReferenceContract": contracts.reference,
        "nativeTextureReferenceContract": contracts.native_reference,
        "templateReadbacks": templates.readbacks,
        "referenceCheck": {
            "nativeBoneCount": len(run.retail_skeleton["bones"]),
            "nativePoseRejections": len(run.retail_pose["rejections"]),
            "nativeSemanticSha256": digest(canonical(native_skeleton.semantics(run.retail_skeleton, run.retail_pose))),
            "nativeCodeExecuted": False,
        },
        "resources": resources,
        "files": {name: {"bytes": len(data), "sha256": digest(data)} for name, data in sorted(files.items())},
        "qualification": {
            "referenceLayoutAndPoseChecksPassed": True,
            "internalPointerCompositionChecked": True,
            "resourceTypedReadbackPassed": include.resources,
            "serializedTextureReferencesAvailable": include.references,
            "nativeCodeExecuted": False,
            "completeNativeResource": False,
            "textureDependenciesResolved": False,
            "resourceLoaderExecuted": False,
            "nativeGpuLayoutValidated": False,
            "hardwareQualified": False,
        },
        "remaining": [
            "Package texture and metadata dependencies before loading; converter readbacks do not replace hardware validation."
        ],
    }


def _observe_materials(run, manifest, files, shader_database_observations):
    """Add the shader selection, parameter cache, update, database, default, policy and remapping observations."""
    manifest["materialShaderSelectionObservations"] = vehicle_material_checks.observe_bindings(manifest, files)
    manifest["materialParameterCacheObservations"] = vehicle_material_checks.observe_cache(
        manifest, files, run.contracts.native_material["parameterCache"]
    )
    manifest["materialUpdateObservations"] = vehicle_material_checks.observe_materials(manifest, files)
    manifest["shaderDatabaseObservations"] = shader_database_observations
    manifest["compiledConstantDefaultObservations"] = shader_constant_defaults.observe(manifest, files)
    manifest["introducedTexturePolicyObservations"] = shader_texture_policies.observe(manifest, files)
    manifest["constantRemappingObservations"] = vehicle_material_checks.observe_remapping(manifest, files)


def build_skeletons(args):
    """Build each PC source resource's native vehicle components up to the requested stage.

    Every component is read back in place and as a relocated copy. Returns the files by name and the
    manifest that describes them.
    """
    run = _open_run(args)
    include = run.include
    templates = _template_checks(run)
    files, resources = {}, []
    for resource_index, (skeleton, pose) in enumerate(
        zip(run.skeletons["resources"], run.pc["resources"], strict=True)
    ):
        item = _skeleton_component(run, skeleton, pose, files)
        _child_component(run, item, files)
        item.row = _resource_row(item)
        resources.append(item.row)
        if include.meshes:
            _mesh_component(run, item, resource_index, files)
        if include.models:
            _model_component(run, item, files)
        if include.materials:
            _material_component(run, item, templates.material_bank, files)
        if include.drawables:
            _drawable_component(run, item, templates.material_bank, files)
        if include.collision:
            _collision_component(run, item, files)
        if include.physics:
            _physics_component(run, item, files)
        if include.fragment:
            _fragment_component(run, item, files)
        if include.references:
            _texture_reference_component(run, item, files)
        if include.resources:
            _resource_envelope(run, item, files)
    _check_inputs_unchanged(run)
    manifest = _manifest(run, templates, resources, files)
    if include.references:
        _observe_materials(run, manifest, files, templates.shader_database)
    return files, manifest


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", choices=STAGES)
    material_runner.add_pc_source_arguments(parser)
    parser.add_argument("--material-report", type=Path, required=True)
    parser.add_argument("--target", type=Path, default=ROOT / "data/targets/ppsa04264-01.010.002.json")
    parser.add_argument("--templates", type=Path, default=build_dir(ROOT) / "retail-templates")
    parser.add_argument("--native-reference", type=Path)
    parser.add_argument("--shader-reference", type=Path, action="append")
    parser.add_argument("--multi-page", action="store_true")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        if assets_dir(ROOT).resolve() not in args.output.resolve().parents:
            raise AssetError("vehicle component output must be a new directory under the host build assets directory")
        if args.output.exists() or args.output.is_symlink():
            raise AssetError("vehicle component output already exists; choose an unused path")
        files, manifest = build_skeletons(args)
        args.output.mkdir(parents=True, exist_ok=False)
        for name, blob in files.items():
            with (args.output / name).open("xb") as stream:
                stream.write(blob)
            if (args.output / name).read_bytes() != blob:
                raise AssetError("component disk readback differs")
        with (args.output / "manifest.json").open("xb") as stream:
            stream.write(canonical(manifest))
        print(
            json.dumps(
                {
                    "stage": args.stage,
                    "resources": len(manifest["resources"]),
                    "files": len(files),
                    "qualification": manifest["qualification"],
                }
            )
        )
        return 0
    except (AssetError, OSError, ValueError, KeyError, TypeError, struct.error) as exc:
        print(str(exc), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
