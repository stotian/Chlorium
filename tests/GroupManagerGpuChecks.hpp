#pragma once
#include "renderer/GroupManager.hpp"
#include "group_fixture/renderer/Renderer.hpp"

#ifdef CHLORIUM_BUFFER_CONTEXT_HEADER
#error Group upload checks must use a real OpenGL context
#endif
bool geode::prelude::mappedUploads = false;

// Only the scene and settings are synthetic. Drive the actual GroupManager,
// read the SSBO after Buffer::flush, then inspect the compute and draw outputs.
static void checkGroupManagerUploads(GLuint original, GLuint preBuffer, GLuint rawBuffer,
                                     GLuint commandBuffer, auto&& run, auto&& draw) {
    const auto closeVector = [](glm::vec2 a, glm::vec2 b) { return glm::length(a - b) < 1e-5f; };
    const auto savedPre = get<PreCulledSprite>(preBuffer);
    auto pre = savedPre;
    pre.startPosition = {.25f, 0.f};
    write(preBuffer, pre);
    for (bool mapped : {false, true}) {
        geode::prelude::mappedUploads = mapped;
        Renderer renderer;
        GroupManager manager(renderer);
        std::array<i16, 10> a{7}, b{8}, c{9};
        GameObject first{&a, 1}, middle{&b, 1}, last{&c, 1};
        cocos2d::CCArray objects{&first, &middle, &last};
        manager.initWithObjects(&objects);
        manager.resetGroupStates();
        manager.bindGroupStateBuffer();
        GLint id = 0;
        glGetIntegeri_v(0x90D3 /* GL_SHADER_STORAGE_BUFFER_BINDING */, GROUP_STATE_BUFFER_BINDING, &id);
        require(id > 0 && manager.getGroupCombinationCount() == 3, "three real group records bound");
        const auto readGroups = [&] { return get<std::array<GroupCombinationState, 3>>(id); };
        const auto checkPose = [&](glm::vec2 position, glm::vec2 xAxis) {
            manager.prepareGroupStateBuffer();
            run();
            const auto sprite = get<RawSprite>(rawBuffer);
            require(get<DrawCommand>(commandBuffer).count == 6, "transformed group survives culling");
            require(closeVector(sprite.position, position), "compute shader receives group position");
            require(closeVector(sprite.localTransform[0], xAxis) &&
                    closeVector(sprite.localTransform[1], {-xAxis.y, xAxis.x}), "compute receives both local matrix columns");
            require(draw()[0] > 250, "transformed sprite covers the expected framebuffer pixel");
        };
        manager.rotateGroup(8, 30.f, false);
        checkPose({.25f, 0}, {1, 0});
        const auto untouched = readGroups()[1];
        manager.moveGroup(7, .125f, 0.f);
        manager.rotateGroup(7, 90.f, false, glm::vec2(0));
        manager.moveGroup(9, .375f, .25f);
        const auto checkpoint = manager.saveState(); // deliberately before the next upload
        const auto stagedAxis = checkpoint.states[0].localTransform[0];
#ifdef CHLORIUM_EXPERIMENTAL_GROUP_ANGLE
        require(closeVector(stagedAxis, {1, 0}), "angle path defers local matrix construction until upload");
        auto shortAngles = checkpoint;
        shortAngles.angles.pop_back();
        require(!manager.restoreState(shortAngles), "short angle snapshot rejected");
#else
        require(closeVector(stagedAxis, {0, -1}), "matrix path updates the local matrix immediately");
#endif
        if (!mapped) std::cout << "GroupManager first column before upload: " << stagedAxis.x << ", " << stagedAxis.y << '\n';
        checkPose({0, -.375f}, {0, -1});
        const auto groups = readGroups();
        require(closeVector(groups[0].offset, {0, -.125f}) && closeVector(groups[2].offset, {.375f, .25f}),
                "flush reaches both ends of a sparse dirty range");
        require(std::memcmp(&untouched, &groups[1], sizeof(untouched)) == 0,
                "intermediate group is unchanged byte for byte");
        auto incomplete = checkpoint;
        incomplete.scaled.pop_back();
        require(!manager.restoreState(incomplete), "short scaling snapshot rejected");
        manager.rotateGroup(7, 90.f, true, glm::vec2(0));
        checkPose({-.375f, 0}, {0, -1});
        manager.resetGroupStates();
        require(!manager.hasGroupStateScaled(0), "reset clears the flag before checkpoint restore");
        manager.toggleGroup(7, false);
        manager.prepareGroupStateBuffer();
        run();
        require(readGroups()[0].opacity == 0.f && get<DrawCommand>(commandBuffer).count == 0,
                "disabled group disappears from the command buffer");
        require(manager.restoreState(checkpoint) && manager.hasGroupStateScaled(0),
                "pre-upload checkpoint restores positional rotation");
        checkPose({0, -.375f}, {0, -1});
        manager.rotateGroup(7, -90.f, false);
        checkPose({0, -.375f}, {1, 0});
        manager.resetGroupStates();
        checkPose({.25f, 0}, {1, 0});
        require(!manager.hasGroupStateScaled(0) && closeVector(readGroups()[2].offset, {0, 0}),
                "reset clears the upload range and scaling flags");
        manager.setGroupOffset(0, {-.25f, -.125f});
        checkPose({0, -.125f}, {1, 0});
        require(closeVector(readGroups()[0].offset, {-.25f, -.125f}),
                "explicit offset change reaches a previously clean GPU range");
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, GROUP_STATE_BUFFER_BINDING, original);
    }
    geode::prelude::mappedUploads = false;
    write(preBuffer, savedPre);
    run();
}
