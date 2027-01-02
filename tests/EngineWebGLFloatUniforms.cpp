// Copyright (C) 2027 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#include "config.h"
#include "WebGLFloatUniformSummit.h"

#include <cstdio>
#include <vector>

using Uniform = WebKit::WebGLFloatUniformSummit;
using Batch = WebKit::WebGLFloatUniformBatchSummit;

struct Context {
    std::vector<Uniform> calls;
    void uniform1f(int location, float x) { calls.push_back({ location, 1, { x } }); }
    void uniform2f(int location, float x, float y) { calls.push_back({ location, 2, { x, y } }); }
    void uniform3f(int location, float x, float y, float z) { calls.push_back({ location, 3, { x, y, z } }); }
    void uniform4f(int location, float x, float y, float z, float w) { calls.push_back({ location, 4, { x, y, z, w } }); }
};

static bool orderAndOwnership()
{
    Batch batch;
    Context gl;
    for (unsigned i = 0; i < Uniform::capacity; ++i) {
        Uniform uniform { static_cast<int>(i % 3), i % 4 + 1, { static_cast<float>(i), 2, 3, 4 } };
        if (!batch.append(uniform))
            return false;
        uniform.values.fill(-1);
    }
    if (batch.append({ 0, 1, { 9 } }) || !Uniform::apply(gl, batch.take()) || !batch.isEmpty())
        return false;
    if (!Uniform::apply(gl, batch.take()) || gl.calls.size() != Uniform::capacity)
        return false;
    for (unsigned i = 0; i < gl.calls.size(); ++i) {
        const auto& call = gl.calls[i];
        if (call.location != static_cast<int>(i % 3) || call.width != i % 4 + 1 || call.values[0] != i)
            return false;
        for (unsigned j = 1; j < 4; ++j) {
            if (call.values[j] != (j < call.width ? j + 1 : 0))
                return false;
        }
    }
    batch.setEnabled(false);
    return !batch.append({ 0, 1, { 5 } }) && batch.isEmpty();
}

static bool limits()
{
    Context gl;
    std::array<Uniform, Uniform::capacity + 1> uniforms;
    uniforms.fill({ 0, 1, { 1 } });
    if (Uniform::apply(gl, uniforms))
        return false;
    for (auto width : { 0u, 5u, 0xffffffffu }) {
        uniforms[0].width = width;
        if (Uniform::apply(gl, std::span { uniforms }.first(1)))
            return false;
    }
    return gl.calls.empty();
}

int main()
{
    if (orderAndOwnership() && limits())
        return 0;
    std::fprintf(stderr, "WebGL float uniform batch order, ownership or limits failed\n");
    return 1;
}
