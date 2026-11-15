from pathlib import Path

root = Path(__file__).resolve().parents[2]
renderer = (root / "research/R4-57/ContinuousRenderer.cpp").read_text(encoding="utf-8")
live_draw = (root / "research/R4-78/LiveDraw.cpp").read_text(encoding="utf-8")
frame_program = (root / "research/R4-78/FrameProgram.hpp").read_text(encoding="utf-8")
builder = (root / "research/R4-04/build_quad_candidate.py").read_text(encoding="utf-8")
cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
packager = (root / "research/R4-04/package_private_fixture.py").read_text(encoding="utf-8")
trace = (root / "research/R4-72/RotationTrace.cpp").read_text(encoding="utf-8")
trace_adapter = (root / "research/R4-72/TraceAdapter.hpp").read_text(encoding="utf-8")

assert '"--live-root-r78": "native-live-root-r78"' in builder
assert 'selected in ("--live-root-r78", "--live-root-measure-r78")' in builder
assert 'flags += ["/DCHLORIUM_LIVE_ROOT_DRAW_R78=1"]' in builder
assert 'sources += [root/"research/R4-72/RotationTrace.cpp",root/"research/R4-72/PointGateway.asm"]' in builder
assert 'sources += [root/"research/R4-78/LiveDraw.cpp"]' in builder
assert 'Mod::get()->getResourcesDir()/"r78-mixed.comp"' in live_draw
assert 'Mod::get()->getResourcesDir()/"r78-canonical.comp"' in live_draw
assert 'name = "resources/" + manifest["id"] + "/" + source.name' in packager
assert trace.count("row.frame=frame") == 2 and trace.count("rows.appendChronological(row)") == 2
assert "rows.push_back(row)" not in trace
assert "rows_.back().frame>row.frame" in trace_adapter
assert "const rotationtrace::History&" in frame_program and "std::span<const Row> rows,unsigned frame" not in frame_program
assert "std::lower_bound" in frame_program and "std::upper_bound" in frame_program
assert 'if(drawn && m_pQuads && m_pBuffersVBO[0] && !first && count==m_uTotalQuads' in renderer
assert 'rotationtrace::livePrepare(this,currentBatch)' in renderer

gpu = renderer.index('if(result==chlorium::research::liveroot::Status::gpu)')
fallback = renderer.index('if(result==chlorium::research::liveroot::Status::native)')
gpu_body = renderer[gpu:fallback]
assert 'NativeVertexLease lease(m_pBuffersVBO[0],m_bDirty,m_pBuffersVBO[0]);drawNative();' in gpu_body
assert gpu_body.count('drawNative();') == 1
assert gpu_body.count('liveroot::submitted();') == 1
assert gpu_body.index('drawNative();') < gpu_body.index('liveroot::submitted();')
fallback_body = renderer[fallback:renderer.index('#endif', fallback)]
assert fallback_body.count('drawNative();') == 1
assert 'liveroot::submitted();' not in fallback_body
assert fallback_body.index('markNativeVboDirtyForFallback(m_bDirty)') < fallback_body.index('drawNative();')
assert 'option(CHLORIUM_EXPERIMENTAL_STATIC_RENDERER "Build the incomplete Bismuth GPU replacement (development only)" OFF)' in cmake
assert 'option(CHLORIUM_EXPERIMENTAL_NATIVE_QUADS "Canonical native renderer and exact Area quotient reuse" ON)' in cmake
assert 'option(CHLORIUM_NATIVE_VERTEX_PARITY "Preserve native shader, uniforms and index storage" ON)' in cmake
assert 'set(SOURCES src/renderer/NativeAreaDivisions.cpp' in cmake
assert 'src/renderer/hooks.cpp' not in cmake[cmake.index('if(CHLORIUM_EXPERIMENTAL_NATIVE_QUADS)'):cmake.index('add_library(Chlorium')]
print("PASS R78 draw call graph, full-atlas gate, post-draw accounting, failure restoration and unchanged canonical default")
