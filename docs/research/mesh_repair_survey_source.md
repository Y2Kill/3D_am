# Mesh diagnostics and repair — research for 3D_am

**Evidence checked:** 2026-12-22. Scope: STL, OBJ, 3MF triangle meshes, up to approximately 10 million triangles; desktop C++20 / Qt 6.10, Windows and Linux. Offline operation, modular integration, preserved original files, reproducible builds. License policy: MIT, BSD, Apache-2.0, zlib, and dynamically linked LGPL. GPL/AGPL implementations are references only. MPL-2.0 is not on the stated whitelist and needs explicit approval.

**Bottom line:** evaluate **Geogram** first for advanced surface repair, **OpenMesh** for topology editing, **Manifold** for validating and combining already nearly valid solids, and **OpenVDB** for optional destructive reconstruction. Implement a small independent diagnostic layer which operates on the raw triangle soup before any of these libraries can normalize or discard defects.

## 1. Comparison

D = diagnosis; R = repair; U = not verified; W/L = Windows/Linux. A capability does not imply success on arbitrary meshes. Versions refer to the cited release or documentation snapshot. No benchmark was run.

| Tool | Integration / API | Diagnostics | Repair | Large meshes / method | License / dependencies | Maintenance / platforms | Assessment |
|---|---|---|---|---|---|---|---|
| [Geogram](#geogram) | Native C++, CLI examples | AABB, intersections, topology | Weld, duplicate facets, holes, intersection refinement, shell selection | Spatial acceleration, exact predicates; peak memory U | BSD-3; **exclude restricted Triangle/TetGen** | 1.10.1, W/L | Leading advanced candidate, build audit required |
| [OpenMesh](#openmesh) | C++ halfedge | Connectivity, boundary, topology | Local split/collapse/delete; custom repair implementation | Halfedge overhead; raw soup must be analyzed first | BSD-3 | 11.0, W/L | Good topology toolkit |
| [Manifold](#manifold) | C++ | Constructor status | Best-effort seam merge; Boolean solids | Topologically robust Boolean operations | Apache-2.0; configured dependencies audit | 4.0.0, W/L compiler support | Complement, not full healer |
| [OpenVDB](#openvdb) | C++ sparse grid | Distance field, not mesh diagnostics | Volumetric reconstruction of closed, defective surfaces | Sparse SDF; memory depends on voxel resolution | Apache-2.0 current; oneTBB Apache-2.0 | 14.0.0, W/L build test required | Optional destructive repair |
| [VTK](#vtk) | C++ filters | Edge types, components, quality | Weld, duplicate faces, holes, orientations | Filter pipeline, copies; 10M U | BSD-3 core; dependency audit incl. Eigen | 9.7 series, W/L | Strong if VTK already selected |
| [DirectXMesh](#directxmesh) | C++ data processing | Index/adjacency validation | Clean, split bow-tie vertices | uint16/32; memory U | MIT; DirectXMath MIT | 2026-12-14 source; W/WSL, native L U | Useful limited complement |
| [PMP Library](#pmp-library) | C++20 halfedge | Connectivity | Hole triangulation, fairing, remeshing | Surface algorithms; 10M U | MIT; Eigen MPL-2.0 | 3.0.0, W/L | Conditional MPL approval |
| [Open3D](#open3d) | C++ / Python | Non-manifold edges/vertices, intersecting face pairs, watertightness | Duplicate/degenerate removal, normal orientation, holes, deletion of offending faces | Full meshes, tensor/legacy copies; intersection complexity U | MIT; Eigen MPL-2.0, other deps | 0.20.0, W/L | Powerful conditional diagnostic toolkit |
| [Assimp](#assimp-and-lib3mf) | C++ importer | Invalid data, degenerate primitives | Join identical vertices, normal generation, cleanup | Import postprocess; not solid repair | BSD-3 core | 6.0.6 observed; W/L | Import helper |
| [lib3mf](#assimp-and-lib3mf) | C++ format API | Manifold/oriented Boolean result | Set corrected geometry; no verified generic healer | Format-aware indexed mesh and properties | BSD-2; zlib, libzip, others | 2.5.0, W/L | 3MF validation and writeback |
| [Trimesh](#trimesh) | Python library / separate worker | Broken faces, watertightness, winding | Small holes, normals, winding | NumPy arrays; optional acceleration; 10M U | MIT; NumPy BSD; optional deps audit | 5.2.5 docs | Reference/test oracle; optional worker |
| [CGAL](#cgal-and-libigl) | C++ templates | Extensive mesh/soup diagnostics | Orientation, stitching, holes, degeneracies, intersection resolution | Exact predicates/constructions; cost varies | Repair packages GPL/commercial | 6.2.1 docs, W/L | Reference only |
| [libigl](#cgal-and-libigl) | C++ / Eigen | Topology, winding numbers | CGAL-backed intersections/Booleans, processing | Matrix arrays; 10M U | MPL-2.0; copyleft CGAL optional | Current docs; newest tag U | Reference/conditional subset |
| [MeshLib](#meshlib) | C++ / language bindings | Extensive SDK | Local and voxel repairs | Vendor claims fast; 10M U | Non-commercial/education or paid commercial | Active repo; newest tag U | Excluded by policy |
| [MeshFix / PyMeshFix](#standalone-references) | CLI/C++/Python | Defect repair focused | Holes, non-manifoldness, intersections | Assumes single closed solid | GPL-3.0-or-later/commercial | PyMeshFix 0.18.1 docs | Reference |
| [ADMesh](#standalone-references) | C library/CLI, STL | Disconnected facets, normals | Nearby facets, hole filling, normals | STL oriented; 10M U | GPL-2.0-or-later | 0.98.1 docs; latest U | Reference |
| [MeshLab / PyMeshLab](#standalone-references) | GUI/Python filters | Topology, intersections | Many cleanup and reconstruction filters | Surface mesh editing | GPL-3.0 | MeshLab 2025.07, W/L | Reference |
| [OrcaSlicer / PrusaSlicer](#standalone-references) | GUI | Printable geometry warnings | Automatic fix model | Slicing-specific assumptions | AGPL-3.0 | Active W/L | Reference |
| [Blender 3D Print Toolbox](#standalone-references) | GUI addon | Solidness, printability, thickness | Make Manifold | Blender mesh operations | GPL family | Active extension; W/L | UX/reference |
| [Cura Mesh Tools](#standalone-references) | Python/Cura plugin | Mesh analysis | Simple holes, cleanup | Python / Cura scene | AGPL-3.0-or-later | Release branch; W/L | Reference |

## 2. Library evidence

### Geogram

**1.10.1 (2026-09-01),** [release](https://github.com/BrunoLevy/geogram/releases), [API and exact arithmetic overview](https://brunolevy.github.io/geogram/). Native C++ surface/volume mesh library, with official [Linux](https://github.com/BrunoLevy/geogram/wiki/compiling_Linux) and [Windows](https://github.com/BrunoLevy/geogram/wiki/compiling_Windows) build guides. No Qt dependency is required for the proposed geometry-only adapter; verify the exact headless configuration.

- [mesh_repair API](https://brunolevy.github.io/geogram/namespaceGEO.html) accepts flags and explicit weld tolerance; [repair flags](https://brunolevy.github.io/GraphiteThree/mesh__repair_8h.html) include colocating vertices, duplicate facets and triangulation.
- [fill_holes](https://brunolevy.github.io/geogram/mesh__fill__holes_8h.html) bounds repair by hole area and edge count.
- [MeshSurfaceIntersection](https://brunolevy.github.io/geogram/mesh__surface__intersection_8h_source.html) provides intersection processing, internal shell removal and coplanar simplification; [intersection example](https://github.com/BrunoLevy/geogram/blob/main/src/examples/geogram/intersect/main.cpp) has a dry-run setting. [Boolean guide](https://github.com/BrunoLevy/geogram/wiki/BooleanOps) explains numerical limitations, including rounding of intersection points. Revalidate after repair. Internal shells can be intentional cavities; never remove them by default.
- [MeshFacetsAABB](https://github.com/BrunoLevy/geogram/blob/main/src/lib/geogram/mesh/mesh_AABB.h) can also serve the preview's ray/segment queries. Exact diagnostic face-ID export and 10M performance U.

**Critical license caveat:** [core BSD-3-Clause](https://github.com/BrunoLevy/geogram/blob/main/LICENSE) does not cover all bundled sources. [Historical 1.9.6 build file](https://sources.debian.org/src/geogram/1.9.6-1/src/lib/geogram/CMakeLists.txt) shows TetGen and Triangle inclusion. [TetGen AGPL](https://wias-berlin.de/software/tetgen/FAQ-license.jsp?lang=0); [Triangle restricted commercial redistribution](https://www.cs.cmu.edu/~quake/showme.html). Disable both, graphics, examples and other optional components as appropriate; [maintainer build discussion](https://github.com/BrunoLevy/geogram/discussions/124) lists GEOGRAM_WITH_TETGEN=OFF, GEOGRAM_WITH_TRIANGLE=OFF and GEOGRAM_WITH_GRAPHICS=OFF. Confirm actual target flags and all compiled source/licenses for the pinned tag; demonstrate surface repair still works. **Do not approve the default package wholesale.**

### OpenMesh

[11.0 current](https://www.graphics.rwth-aachen.de/software/openmesh/download/) supports W/L. [Official license](https://www.graphics.rwth-aachen.de/software/openmesh/license/) is BSD-3-Clause for versions 4.0 onward. [Project](https://www.graphics.rwth-aachen.de/software/openmesh/) is a native polygon mesh structure with Python bindings.

Useful as an editable halfedge representation and for local topology operations, not an automatic arbitrary-solid repair engine. [Importer implementation (10.0)](https://www.graphics.rwth-aachen.de/media/openmesh_static/Documentations/OpenMesh-10.0-Documentation/a00476_source.html) rejects bad indices/repeated vertices and can split faces into separate vertices to address failed insertion. Hence importing a damaged soup directly can hide the original problem. Retain independent source IDs, diagnostics and connectivity. Robust self-intersection repair, automatic hole filling in core and 10M benchmarks remain U.

### Manifold

**4.0.0 (2026-12-09)** [release notes](https://github.com/elalish/manifold/releases). [Apache-2.0 repository](https://github.com/elalish/manifold); [build instructions](https://github.com/elalish/manifold/blob/master/README.md) indicate GCC, LLVM, MSVC and optional dependencies.

[MeshGLP::Merge](https://manifoldcad.org/docs/html/structmanifold_1_1_mesh_g_l_p.html) attempts to reconstruct seam connectivity, particularly when merge metadata was lost during file exchange; it explicitly does not guarantee success. Constructing a Manifold from invalid topology returns an error status. [Project documentation](https://manifoldcad.org/docs/html/index.html) recommends a separate repair tool for substantially invalid input and describes manifold-output Boolean operations. Good for merging overlapping valid solids and checking a repair candidate, **not a self-intersection or hole healer for general soups**. Topological validity must not replace independent geometric intersection testing. Inspect property/material handling and optional dependency choices; throughput U.

### OpenVDB

**14.0.0 (2026-10-29)** [release notes](https://www.openvdb.org/documentation/doxygen/changes.html). [Repository README](https://github.com/AcademySoftwareFoundation/openvdb/blob/master/README.md?plain=1) confirms relicensing from MPL-2.0 to Apache-2.0. The old [website license page](https://www.openvdb.org/license/) still says MPL; rely on the pinned source/license, not that stale page. [MeshToVolume.h](https://www.openvdb.org/documentation/doxygen/MeshToVolume_8h_source.html) carries Apache-2.0.

Mesh-to-SDF conversion accepts a closed but not necessarily manifold surface, including intersecting and degenerate faces. **Closed input is a requirement of the signed conversion**; never imply that a stock SDF call repairs arbitrary open soups. Conversion back to a surface is a reconstruction, not a lossless topology repair. Voxel size may erase threads, thin walls and small details. Store as a separate derived mesh with conversion parameters and measured deviation. [Dependency documentation](https://www.openvdb.org/documentation/doxygen/dependencies.html) lists C++17 and TBB for core, with optional compression/math libraries; [oneTBB Apache-2.0](https://github.com/uxlfoundation/oneTBB/blob/master/LICENSE.txt). Audit exact vendored sources and libraries. No 10M memory/quality guarantee.

### VTK

**9.7 series** ([release artifact](https://github.com/Kitware/VTK/packages/2400780)); [core BSD-3-Clause and third-party caveat](https://kitware.github.io/vtk-website/about/license.html). Native filters:
- [vtkFeatureEdges](https://vtk.org/doc/nightly/html/classvtkFeatureEdges.html): boundary and non-manifold edges, feature edges; edge-manifold does not guarantee manifold vertices.
- [vtkCleanPolyData](https://vtk.org/doc/nightly/html/classvtkCleanPolyData.html): point merging with tolerance, unused points, degenerate-cell conversion.
- [vtkRemoveDuplicatePolys](https://vtk.org/doc/nightly/html/classvtkRemoveDuplicatePolys.html): duplicate and degenerate polygons; clean point duplicates first.
- [vtkFillHolesFilter](https://vtk.org/doc/nightly/html/classvtkFillHolesFilter.html): find boundary loops and triangulate within size threshold. Large outer boundary loops may be legitimate openings.
  
Useful if the viewer already uses VTK, but not proof of robust global self-intersection repair. Specify minimal filters/modules, verify Eigen and other third-party dependencies against whitelist; data-copy amplification, exact self-intersection diagnostic and repair error behavior U.

### DirectXMesh

[Current README](https://github.com/Microsoft/DirectXMesh) dated December 14, 2026; [release list](https://github.com/microsoft/DirectXMesh/releases) observed May 7, 2026 entry. MIT, with [DirectXMath MIT](https://github.com/microsoft/DirectXMath/blob/main/LICENSE). [Clean](https://github.com/microsoft/DirectXMesh/wiki/Clean) takes native index/adjacency arrays (16-/32-bit), reports duplicated vertices and optionally splits bow-ties. Useful for index and adjacency consistency; no verified watertight or self-intersection repair. Official README lists Windows and WSL GCC, so standalone Linux deployment should be tested before adoption. Not a reason to replace OpenGL rendering with Direct3D.

### PMP Library

[3.0.0 release](https://github.com/pmp-library/pmp-library/releases); [repository MIT](https://github.com/pmp-library/pmp-library). [Installation](https://www.pmp-library.org/installation.html) requires C++20, tests W/L and requires Eigen ≥3.4.0; [hole-filling algorithm](https://www.pmp-library.org/hole_filling.html) triangulates, refines and smooths new geometry. Good specialized patching/remeshing library. Eigen is [MPL-2.0](https://libeigen.gitlab.io/pages/licensing_faq/), outside the strict list; requires policy approval before use. Arbitrary soup repair, self-intersection detection and 10M performance U.

### Open3D

**0.20.0 (2026-09-24),** [official release announcement](https://www.open3d.org/blog/); [MIT and binaries](https://www.open3d.org/). [Legacy TriangleMesh C++ API](https://open3d.org/docs/release/cpp_api/classopen3d_1_1geometry_1_1_triangle_mesh.html) reports non-manifold edges/vertices and intersecting triangle pairs, orientation and watertightness; removes duplicates and degenerates. Non-manifold edge removal deletes smaller adjacent triangles until an edge has at most two incident faces, potentially creating holes. [Tensor FillHoles](https://www.open3d.org/docs/release/cpp_api/classopen3d_1_1t_1_1geometry_1_1_triangle_mesh.html) triangulates boundaries and runs on CPU. Exact intersection complexity not established; benchmark before attempting all pairs on huge meshes. API uses Eigen types; [Eigen MPL-2.0](https://libeigen.gitlab.io/pages/licensing_faq/) requires approval. Other dependencies and optional GUI/ML/GPU components must be audited.

### Assimp and lib3mf

**Assimp:** [6.0.6 observed](https://github.com/assimp/assimp/releases?after=v.5.0.0.rc2), [modified BSD-3 license](https://github.com/assimp/assimp/blob/master/LICENSE), [postprocess flags](https://github.com/assimp/assimp/blob/master/include/assimp/postprocess.h). Handles identical render vertices, invalid normals/UVs, degenerate primitives and normal generation. Import cleanup can change indices or discard information; diagnose unmodified data first. Not a solid-mesh repair kernel. Latest tag and configured dependency bill U.

**lib3mf:** [2.5.0 release (2026-02-24)](https://github.com/3MFConsortium/lib3mf/releases), [BSD-2-Clause package metadata](https://github.com/3MFConsortium/lib3mf/blob/master/conanfile.py), [dependency notices](https://github.com/3MFConsortium/lib3mf/). [MeshObject API](https://lib3mf.readthedocs.io/en/develop/source/Cpp/lib3mf_MeshObject.html) provides IsManifoldAndOriented, SetGeometry and triangle property access. Use for native 3MF validation and preservation of object/component/material context; Boolean validation does not identify all offending faces and is not a guaranteed geometric repair.

### Trimesh

[5.2.5 API documentation](https://trimesh.org/trimesh.repair.html) documents broken face indices, hole fillings and repair of winding/normals. Non-convex hole fan triangulation can produce incorrect results; revalidate. [Package metadata](https://github.com/mikedh/trimesh/blob/main/pyproject.toml) identifies MIT and NumPy dependency, [installation](https://trimesh.org/) describes optional dependencies. Use a separate, optional pinned Python worker for experiments or comparison tests, rather than requiring Python in the C++ core. Newest upstream tag, packaging dependency audit and 10M performance U.

### CGAL and libigl

[CGAL 6.2.1 mesh-repair manual](https://doc.cgal.org/latest/PMP_Mesh_repair/index.html) covers soup orientation, stitching, hole filling, near-degenerate faces, non-manifold defects and autorefinement of intersecting triangles. [Reference manual](https://doc.cgal.org/6.2/PMP_Mesh_repair/group__PkgPMPMeshRepairRef.html) confirms GPL for the repair package. Autorefining intersecting triangles does not necessarily recover intended solid semantics. Excellent reference, incompatible with policy unless separate commercial permission and policy change.

[libigl licensing](https://libigl.github.io/license/) identifies MPL-2.0 core and separate copyleft CGAL functionality; [tutorial](https://libigl.github.io/libigl/tutorial/) discusses intersection resolution and generalized winding numbers. MPL-2.0 not admitted automatically. For a small permissible winding-number experiment consider [SideFX WindingNumber](https://github.com/sideeffects/WindingNumber), MIT, not a mesh healer; build/dependency and robustness claims U.

### MeshLib

[SDK repository](https://github.com/MeshInspector/MeshLib) describes local degeneracy repair, hole filling, self-intersection cutting/filling and voxel reconstruction. [Repository license](https://github.com/MeshInspector/MeshLib/blob/master/LICENSE) and [SDK licensing](https://meshlib.io/documentation/License.html) restrict free use to non-commercial/educational contexts. **Not permissively licensed**, despite source availability. Reference only unless the owner elects to buy and approve a separate license. Vendor speed claims not independently verified.

### Standalone references

- [MeshFix / PyMeshFix 0.18.1](https://pymeshfix.pyvista.org/) (GPLv3+) addresses digitized surfaces, assuming one closed solid ([original description](https://data.mendeley.com/datasets/tftrff2fwt/1)). Can discard/merge intended separate shells; do not copy code.
- [ADMesh 0.98.1 docs](https://admesh.readthedocs.io/en/latest/) (GPLv2+) offers STL-specific checking, neighboring facet connection, holes and normal correction; useful CLI reference for the design of reports.
- [PyMeshLab filters](https://pymeshlab.readthedocs.io/en/latest/filter_list.html) distinguish splitting non-manifold edges from deleting small adjacent faces; include degeneracy removal and hole closure. [MeshLab GPLv3](https://github.com/cnr-isti-vclab/meshlab/blob/main/LICENSE.txt), [release 2025.07](https://github.com/cnr-isti-vclab/meshlab/releases).
- [OrcaSlicer Fix Model](https://www.orcaslicer.com/wiki/print_prepare/prepare_stl_transformation): W/L/macOS and cancellable progress; [PrusaSlicer documentation](https://help.prusa3d.com/article/corrupted-3d-models-for-printing_2205) describes partial automatic repair and Windows Netfabb API. [Orca](https://github.com/OrcaSlicer/OrcaSlicer) and [Prusa](https://github.com/prusa3d/PrusaSlicer) AGPLv3; exact repair algorithms in current releases U.
- [Blender 3D Print Toolbox](https://extensions.blender.org/add-ons/print3d-toolbox/) combines model checks and Make Manifold; valuable UX model. [Cura Mesh Tools](https://github.com/fieldOfView/Cura-MeshTools/blob/release/README.md) provides analysis and simple-hole repairs; [AGPLv3+ source header](https://github.com/fieldOfView/Cura-MeshTools/blob/release/MeshTools.py). Not embedding candidates.

## 3. Recommended architecture and recurring approaches

Qualitative ranking based on verified capabilities above, not statistical prevalence:

1. **Canonical positions plus adjacency:** OpenMesh, Geogram, VTK, Open3D, DirectXMesh. Distinguish source corners/render vertices from geometric vertices; use exact merge by default, tolerance only by explicit policy.
2. **Local cleanup:** Geogram, VTK, Open3D, Assimp, MeshLab. Duplicate faces, unused vertices and degenerate facets; do not equate small area with corruption.
3. **Boundary and orientation repair:** VTK, Geogram, PMP, Trimesh, CGAL, MeshFix. Detect boundary loops; patch only bounded, user-approved holes; propagate coherent winding per component.
4. **Non-manifold repair with explicit trade-off:** Open3D deletes faces; MeshLab offers deletion or splitting. Splitting can create open boundaries, deleting can remove legitimate geometry.
5. **Intersection refinement and shell classification:** Geogram and CGAL. Robust predicates matter for near-coplanar triangles; intersection removal alone cannot establish intended inside/outside.
6. **Volumetric reconstruction:** OpenVDB and MeshLib. Last resort; report deviation and lost features. Never market this as lossless healing.

### Diagnostic contract (proposal)

- Read-only diagnostics on source geometry: invalid indices, nonfinite coordinates, repeated triangle corners, exact/tolerance duplicate positions, repeated/opposite faces, zero/near-zero areas, open boundary edges and loops, >2-face edges, bow-tie vertices, orientation contradictions, disconnected components, self/inter-component intersections, nested shells, signed volume when valid.
- Return machine-readable defect codes, severity, original object/face/vertex IDs, samples/locations, count, tolerances, backend/version and completed/skipped/failed status. Highlight problem geometry in existing preview.
- Distinguish valid open surfaces from required printable solids. Check wall thickness/overhang separately as printability analysis, not automatic repair criteria.
- For 3MF preserve component transforms/materials/object metadata; for OBJ preserve UVs and seams independently from topological welds.

### Repair contract (proposal)

Three explicit modes: **conservative** (structural cleanup), **topological** (weld/split/patch/orient), **reconstructive** (SDF/remesh). Preview before/after, show deviations, component and face counts, preserve original ZIP bytes; repaired mesh stored as derivative with input SHA-256, operation sequence, tolerance, warnings and backend version. No automatic replacement of source. Cancellation should discard staged outputs. Re-run independent diagnostics after each repair.

### 10M triangle engineering budget (derived estimate)

For 10M triangles, a sorted undirected-edge occurrence array has 30M entries. At 12–16 bytes per entry it requires **360–480 MB**, plus indexed positions, indices, sorting workspace, BVH and repair output. A naive all-pairs intersection search has roughly **50 trillion pairs**, so spatial acceleration and bounded result storage are essential. These estimates are arithmetic assumptions, not library measurements.

Build a fixture suite: closed cube, isolated face, bow-tie vertex, duplicate/reversed triangle, T-junction, missing patch, intersecting shells, nested legitimate cavity, open sheet, thin wall and 1M/5M/10M real STL/OBJ/3MF examples. Measure peak RAM, wall time, cancellation latency, retained IDs, volume/area and two-sided surface deviation, repeatability, independent post-repair checks and unchanged source hash.

## 4. Selection and uncertainty

**Prototype order:** (1) independent soup validator + Geogram pinned minimal build; (2) OpenMesh for local edits if needed; (3) Manifold for valid-solid operations; (4) OpenVDB as optional advanced reconstruction plugin. VTK is especially sensible if adopted for previews; do not add it solely for small cleanup operations before benchmarking lighter tools. Assimp/lib3mf are format adapters. PMP/Open3D require an explicit MPL-2.0 dependency decision. CGAL/libigl, MeshFix, ADMesh, slicers and MeshLab can guide algorithms or external user-operated workflows without copying restricted implementation code.

**Unverified:** actual 10M-triangle performance, worst-case memory, backend cancellation/determinism, preservation of all UV/material/face IDs, robust handling of all self-intersection cases, full signed-volume/nesting behavior, exact transitive SBOMs, latest versions where not identified, and W/L native builds where noted. No library should be accepted for redistribution until its exact configuration is audited. No dedicated Deep Research execution mode was available; this report uses iterative primary-source web searches, documentation and release/source inspection, not compiled tests.
