#include "ProfilerView.hpp"

#include "core/Log.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace game {

namespace {

// Main loop phases registered in Game::run, stacked bottom to top.
constexpr const char* PHASES[] = {"Eingabe + Konsole", "Simulation", "UI", "Render", "Nach Frame"};
constexpr int PHASE_COUNT = static_cast<int>(sizeof(PHASES) / sizeof(PHASES[0]));
const ImU32 PHASE_COLORS[PHASE_COUNT] = {IM_COL32(120, 120, 200, 255), IM_COL32(90, 180, 110, 255), IM_COL32(200, 170, 70, 255),
                                         IM_COL32(210, 100, 80, 255), IM_COL32(150, 110, 170, 255)};

int scopeId(const char* name) {
    for (int i = 0; i < prof::scopeCount(); ++i)
        if (std::strcmp(prof::scopeName(i), name) == 0) return i;
    return -1;
}

int counterId(const char* name) {
    for (int i = 0; i < prof::counterCount(); ++i)
        if (std::strcmp(prof::counterName(i), name) == 0) return i;
    return -1;
}

} // namespace

void ProfilerView::sampleRates(const ProfilerContext& ctx) {
    const auto now = std::chrono::steady_clock::now();
    const double dt = std::chrono::duration<double>(now - lastSample_).count();
    if (dt < 0.5) return;
    const auto cats = ctx.jobs->categoryStats();
    const auto busy = ctx.jobs->workerBusyMs();
    jobRate_.assign(cats.size(), 0.0);
    for (size_t i = 0; i < cats.size(); ++i)
        if (i < lastCompleted_.size()) jobRate_[i] = (cats[i].completed - lastCompleted_[i]) / dt;
    workerLoad_.assign(busy.size(), 0.0);
    for (size_t i = 0; i < busy.size(); ++i)
        if (i < lastBusy_.size()) workerLoad_[i] = std::clamp((busy[i] - lastBusy_[i]) / (dt * 1000.0), 0.0, 1.0);
    lastCompleted_.clear();
    for (const auto& c : cats) lastCompleted_.push_back(c.completed);
    lastBusy_ = busy;
    lastSample_ = now;
    memory_ = ctx.world->memoryStats();
}

void ProfilerView::drawGraph(const std::vector<prof::FrameRecord>& frames) {
    const float width = ImGui::GetContentRegionAvail().x, height = 150.0f;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + width, p0.y + height);
    ImGui::InvisibleButton("##graph", ImVec2(width, height));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, IM_COL32(20, 22, 26, 255));
    if (frames.empty()) return;

    std::vector<float> sorted;
    for (const auto& f : frames) sorted.push_back(std::max(f.frameMs, f.gpuMs));
    std::sort(sorted.begin(), sorted.end());
    const float target = 1000.0f / targetFps_;
    float scale = std::max(target * 1.5f, sorted[static_cast<size_t>(sorted.size() * 0.95)] * 1.25f);
    scale = std::pow(2.0f, std::ceil(std::log2(scale)));
    auto y = [&](float ms) { return p1.y - std::min(ms / scale, 1.0f) * height; };

    int phaseIds[PHASE_COUNT];
    for (int i = 0; i < PHASE_COUNT; ++i) phaseIds[i] = scopeId(PHASES[i]);
    const float bw = width / static_cast<float>(prof::HISTORY > 0 ? std::max<size_t>(frames.size(), 60) : 60);
    const float x0 = p1.x - bw * frames.size();
    for (size_t i = 0; i < frames.size(); ++i) {
        const prof::FrameRecord& f = frames[i];
        const float xa = x0 + bw * i, xb = xa + std::max(1.0f, bw - (bw > 3 ? 1.0f : 0.0f));
        dl->AddRectFilled(ImVec2(xa, y(f.frameMs)), ImVec2(xb, p1.y), IM_COL32(70, 70, 76, 255)); // rest of the frame
        float acc = 0;
        for (int k = 0; k < PHASE_COUNT; ++k) {
            if (phaseIds[k] < 0) continue;
            const float ms = f.scopeMs[phaseIds[k]];
            dl->AddRectFilled(ImVec2(xa, y(acc + ms)), ImVec2(xb, y(acc)), PHASE_COLORS[k]);
            acc += ms;
        }
    }
    for (size_t i = 1; i < frames.size(); ++i)
        dl->AddLine(ImVec2(x0 + bw * (i - 0.5f), y(frames[i - 1].gpuMs)), ImVec2(x0 + bw * (i + 0.5f), y(frames[i].gpuMs)),
                    IM_COL32(255, 255, 255, 220), 1.5f);
    // Target frame time and scale.
    dl->AddLine(ImVec2(p0.x, y(target)), ImVec2(p1.x, y(target)), IM_COL32(80, 220, 255, 160));
    dl->AddText(ImVec2(p0.x + 4, y(target) - 14), IM_COL32(80, 220, 255, 200), std::format("{:.1f} ms", target).c_str());
    dl->AddText(ImVec2(p0.x + 4, p0.y + 2), IM_COL32(200, 200, 200, 200), std::format("{:.0f} ms", scale).c_str());

    if (ImGui::IsItemHovered()) {
        const float mx = ImGui::GetIO().MousePos.x;
        const int i = static_cast<int>((mx - x0) / bw);
        if (i >= 0 && i < static_cast<int>(frames.size())) {
            const prof::FrameRecord& f = frames[i];
            dl->AddRect(ImVec2(x0 + bw * i, p0.y), ImVec2(x0 + bw * (i + 1), p1.y), IM_COL32(255, 255, 255, 120));
            ImGui::BeginTooltip();
            ImGui::Text("Frame %llu: %.2f ms (%.0f FPS), GPU %.2f ms", static_cast<unsigned long long>(f.index), f.frameMs,
                        1000.0 / std::max(0.001f, f.frameMs), f.gpuMs);
            ImGui::Separator();
            for (int s = 0; s < prof::scopeCount(); ++s)
                if (f.scopeMs[s] > 0.005f) ImGui::Text("%-26s %7.2f ms", prof::scopeName(s), f.scopeMs[s]);
            ImGui::Separator();
            for (int g = 0; g < prof::gpuPassCount(); ++g) ImGui::Text("GPU %-22s %7.2f ms", prof::gpuPassName(g), f.gpuPassMs[g]);
            ImGui::EndTooltip();
        }
    }
    // Legend.
    for (int k = 0; k < PHASE_COUNT; ++k) {
        const ImVec2 c = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetTextLineHeight();
        ImGui::GetWindowDrawList()->AddRectFilled(c, ImVec2(c.x + h, c.y + h), PHASE_COLORS[k]);
        ImGui::Dummy(ImVec2(h, h));
        ImGui::SameLine();
        ImGui::TextUnformatted(PHASES[k]);
        ImGui::SameLine();
    }
    ImGui::TextUnformatted("| weiss: GPU | grau: Rest | blau: Ziel");
}

void ProfilerView::draw(const ProfilerContext& ctx) {
    if (!open) return;
    sampleRates(ctx);
    ImGui::SetNextWindowSize(ImVec2(620, 760), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 640, 40), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.9f);
    if (!ImGui::Begin("Profiler (F5)", &open)) {
        ImGui::End();
        return;
    }
    const auto frames = prof::history(windowFrames_);
    const prof::Summary s = prof::summarize(frames);
    ImGui::Text("%.0f FPS   Frame %.2f ms (p95 %.2f, p99 %.2f, max %.2f)   GPU %.2f ms", 1000.0 / std::max(0.001, s.frameAvg),
                s.frameAvg, s.frameP95, s.frameP99, s.frameMax, s.gpuAvg);
    bool paused = prof::paused();
    if (ImGui::Checkbox("Pause", &paused)) prof::setPaused(paused);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);
    ImGui::SliderInt("Frames", &windowFrames_, 30, prof::HISTORY);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(100);
    ImGui::SliderFloat("Ziel-FPS", &targetFps_, 30.0f, 240.0f, "%.0f");
    ImGui::SameLine();
    if (prof::tracing()) ImGui::TextColored(ImVec4(1, 0.5f, 0.3f, 1), "Trace laeuft ...");
    else if (ImGui::Button("Trace 5 s")) {
        const auto stamp = std::chrono::system_clock::now().time_since_epoch().count() / 1000000;
        prof::startTrace(5.0, "trace_" + std::to_string(stamp) + ".json");
    }
    drawGraph(frames);

    if (ImGui::CollapsingHeader("CPU (Hauptthread, inklusiv)", ImGuiTreeNodeFlags_DefaultOpen) &&
        ImGui::BeginTable("cpu", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Bereich");
        ImGui::TableSetupColumn("Mittel ms");
        ImGui::TableSetupColumn("Max ms");
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < s.scopesAvg.size(); ++i) {
            if (s.scopesMax[i].second <= 0.0) continue; // worker-only scopes (jobs)
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(s.scopesAvg[i].first.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%.3f", s.scopesAvg[i].second);
            ImGui::TableNextColumn();
            ImGui::Text("%.3f", s.scopesMax[i].second);
        }
        ImGui::EndTable();
    }
    if (ImGui::CollapsingHeader("GPU", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& [name, ms] : s.gpuPassesAvg) ImGui::Text("%-16s %7.3f ms", name.c_str(), ms);
        ImGui::TextDisabled("(%s)", ctx.renderer->deviceName());
    }
    if (ImGui::CollapsingHeader("Jobs", ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto cats = ctx.jobs->categoryStats();
        if (ImGui::BeginTable("jobs", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            for (const char* h : {"Kategorie", "wartend", "laeuft", "pro s", "Mittel ms", "Max ms"}) ImGui::TableSetupColumn(h);
            ImGui::TableHeadersRow();
            for (size_t i = 0; i < cats.size(); ++i) {
                const auto& c = cats[i];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(c.name);
                ImGui::TableNextColumn();
                ImGui::Text("%llu", c.queued);
                ImGui::TableNextColumn();
                ImGui::Text("%llu", c.running);
                ImGui::TableNextColumn();
                ImGui::Text("%.0f", i < jobRate_.size() ? jobRate_[i] : 0.0);
                ImGui::TableNextColumn();
                ImGui::Text("%.2f", c.completed ? c.totalMs / static_cast<double>(c.completed) : 0.0);
                ImGui::TableNextColumn();
                ImGui::Text("%.2f", c.maxMs);
            }
            ImGui::EndTable();
        }
        ImGui::TextUnformatted("Worker-Auslastung:");
        for (size_t i = 0; i < workerLoad_.size(); ++i) {
            ImGui::SameLine();
            ImGui::ProgressBar(static_cast<float>(workerLoad_[i]), ImVec2(60, 0), std::format("{:.0f}%", workerLoad_[i] * 100).c_str());
        }
    }
    if (ImGui::CollapsingHeader("Speicher", ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto gs = ctx.gpu->stats();
        const float bricks = static_cast<float>(gs.bricksUsed) / std::max(1u, gs.bricksCapacity);
        ImGui::ProgressBar(bricks, ImVec2(-1, 0),
                           std::format("Bricks {} / {} ({:.0f} %, {:.0f} MB)", gs.bricksUsed, gs.bricksCapacity, bricks * 100,
                                       gs.bricksUsed * sizeof(Brick) / 1048576.0)
                               .c_str());
        ImGui::ProgressBar(static_cast<float>(gs.recordsUsed) / std::max(1u, gs.recordsCapacity), ImVec2(-1, 0),
                           std::format("Chunk-Records {} / {}", gs.recordsUsed, gs.recordsCapacity).c_str());
        auto plot = [&](const char* name, const char* label) {
            const int id = counterId(name);
            if (id < 0 || frames.empty()) return;
            std::vector<float> v;
            for (const auto& f : frames) v.push_back(f.counters[id]);
            const float mx = *std::max_element(v.begin(), v.end());
            ImGui::PlotLines(label, v.data(), static_cast<int>(v.size()), 0, std::format("{:.1f} (max {:.1f})", v.back(), mx).c_str(),
                             0.0f, std::max(1.0f, mx * 1.1f), ImVec2(-120, 40));
        };
        plot("Bricks %", "Bricks %");
        plot("Upload KB", "Upload KB/Frame");
        plot("Jobs offen", "Jobs offen");
        ImGui::Text("CPU-Chunks: %.0f MB, bearbeitete Chunks %zu", memory_.cpuMB, memory_.modifiedChunks);
        if (ImGui::BeginTable("levels", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            for (const char* h : {"Ebene", "Chunks", "mit Daten", "dichte Bricks"}) ImGui::TableSetupColumn(h);
            ImGui::TableHeadersRow();
            for (int l = 0; l < ctx.world->settings().levels; ++l) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("L%d", l);
                ImGui::TableNextColumn();
                ImGui::Text("%zu", memory_.entries[l]);
                ImGui::TableNextColumn();
                ImGui::Text("%zu", memory_.denseChunks[l]);
                ImGui::TableNextColumn();
                ImGui::Text("%zu", memory_.denseBricks[l]);
            }
            ImGui::EndTable();
        }
    }
    ImGui::End();
}

void ProfilerView::logSummary(const ProfilerContext& ctx, int frameCount) {
    const prof::Summary s = prof::summarize(prof::history(frameCount));
    log::info("Profil ueber {} Frames: Frame {:.2f} ms (p50 {:.2f}, p95 {:.2f}, p99 {:.2f}, max {:.2f}) = {:.1f} FPS, GPU {:.2f} ms",
              s.frames, s.frameAvg, s.frameP50, s.frameP95, s.frameP99, s.frameMax, 1000.0 / std::max(0.001, s.frameAvg), s.gpuAvg);
    for (size_t i = 0; i < s.scopesAvg.size(); ++i)
        if (s.scopesMax[i].second > 0.0)
            log::info("  CPU {:28} {:8.3f} ms  (max {:.3f})", s.scopesAvg[i].first, s.scopesAvg[i].second, s.scopesMax[i].second);
    for (const auto& [name, ms] : s.gpuPassesAvg) log::info("  GPU {:28} {:8.3f} ms", name, ms);
    for (size_t i = 0; i < s.countersAvg.size(); ++i)
        log::info("  {:32} {:10.1f}  (max {:.1f})", s.countersAvg[i].first, s.countersAvg[i].second, s.countersMax[i].second);
    for (const auto& c : ctx.jobs->categoryStats())
        log::info("  Jobs {:27} wartend {:5}  fertig {:7}  Mittel {:6.2f} ms  max {:6.2f} ms", c.name, c.queued, c.completed,
                  c.completed ? c.totalMs / static_cast<double>(c.completed) : 0.0, c.maxMs);
    const auto m = ctx.world->memoryStats();
    const auto gs = ctx.gpu->stats();
    log::info("  Speicher: Bricks {}/{} ({:.0f}%), CPU-Chunks {:.0f} MB, Chunks mit Daten je Ebene: {}", gs.bricksUsed,
              gs.bricksCapacity, 100.0 * gs.bricksUsed / std::max(1u, gs.bricksCapacity), m.cpuMB, [&] {
                  std::string r;
                  for (int l = 0; l < ctx.world->settings().levels; ++l) r += std::to_string(m.denseChunks[l]) + " ";
                  return r;
              }());
}

} // namespace game
