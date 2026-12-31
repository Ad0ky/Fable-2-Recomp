// Ports 2281 to 2283 (renut_lsfg_keep_2d; the user, 2026-12-30: "make lfsg not effect 2D UI elements or movies", "universally"), the present's half: the
// picture without the 2D, drawn as the scan-out will draw the frame, and what the generator gets of each frame. Included by present.cpp, in its
// unnamed namespace. The rules: render/flat_picture_rule.h (Feed), render/flat_cover_rule.h; the draw that lays the 2D over: lsfg_flat_light_ps.

struct Bare {
  // The pictures without the 2D: display-sized, RGBA8, each untouched while a job may read it. A job reads its own (the 2D is laid over by it) and,
  // where the generator's copies are smaller than the display, the one before. The present thread is done with job n - 3 when frame n is drawn
  // (SubmitFrame of frame n - 1 waited for its slot, whose last job that is): three images, or four.
  static constexpr uint32_t kMost = 4;
  std::unique_ptr<plume::RenderTexture> texture[kMost];
  std::unique_ptr<plume::RenderFramebuffer> framebuffer[kMost];
  uint32_t width = 0, height = 0, count = 0, at = 0;
  std::unique_ptr<plume::RenderShader> seen_ps;
  std::unique_ptr<plume::RenderPipeline> seen_pipeline;
  bool failed = false;     // no memory, or no pipeline: not tried again
  bool generated = false;  // the last present went to the generator
  bool active = false;     // the generator may hold pictures without 2D
  bool taken = false;      // this frame's is in texture[at]
  ScanOutPlan plan;        // ... drawn so
  uint32_t ramp = 0;       // ... with this version of the gamma ramp
  PresentImage last;       // the image last presented (its sizes, exponent and box)
  uint32_t out_w = 0, out_h = 0;
  uint32_t kept_turn = 0;
  bool told = false;       // the renderer said something of the frame to come
  lsfg_bare::Shown shown;
  flat_picture::Feed feed;
  // The ten seconds' line.
  uint32_t frames = 0, seen = 0, cut = 0, no_2d = 0, whole = 0, flat = 0, again = 0, hidden = 0;
  uint64_t number = 0;     // of all frames
  const char *said = nullptr;
  uint32_t said_lines = 0;
  std::chrono::steady_clock::time_point line_at{}, said_at{};
};
Bare g_bare;

bool KeepOn() { return REXCVAR_GET(renut_lsfg_keep_2d) && banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed) != 2281; }
bool SeenOn() { return REXCVAR_GET(renut_lsfg_keep_2d_seen_through) && banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed) != 2283; }

[[gnu::cold, gnu::noinline]] bool MakeBareLocked(VideoState &s, uint32_t w, uint32_t h, uint32_t count) {
  Bare &b = g_bare;
  if (b.width != w || b.height != h) {  // (another size comes with a swap chain rebuilt, which waited for every job)
    for (uint32_t i = 0; i < Bare::kMost; ++i) {
      b.framebuffer[i].reset();
      b.texture[i].reset();
    }
    b.count = b.at = 0;
  }
  b.width = b.height = 0;
  for (uint32_t i = b.count; i < count; ++i) {  // (one more, where the generator's own size was made smaller: the others are in use)
    plume::RenderTextureDesc desc = plume::RenderTextureDesc::Texture2D(w, h, 1, plume::RenderFormat::R8G8B8A8_UNORM);
    desc.flags |= plume::RenderTextureFlag::RENDER_TARGET | plume::RenderTextureFlag::NO_COMPRESSION;
    b.texture[i] = s.device->createTexture(desc);
    const plume::RenderTexture *attachment = b.texture[i].get();
    b.framebuffer[i] = b.texture[i] ? s.device->createFramebuffer(plume::RenderFramebufferDesc(&attachment, 1)) : nullptr;
    if (!b.framebuffer[i]) {
      b.texture[i].reset();  // (those that are there may be in use: kept)
      b.failed = true;
      REXLOG_WARN("[lsfg 2D] no memory for {} pictures of {}x{}: frame generation goes on with the 2D in it", count, w, h);
      return false;
    }
  }
  b.width = w, b.height = h, b.count = count;
  REXLOG_INFO("[lsfg 2D] {} pictures of {}x{} without the 2D ({:.1f} MB; renut_lsfg_keep_2d)", count, w, h, double(count) * w * h * 4 / 1048576.0);
  return true;
}
[[gnu::cold, gnu::noinline]] bool MakeSeenPipelineLocked(VideoState &s) {
  Bare &b = g_bare;
  static bool tried = false;
  if (std::exchange(tried, true))
    return false;
  b.seen_ps = CreateHostShader(s.device.get(), HostShaderBlob{nullptr, 0, nullptr, 0, g_lsfg_seen_ps_deko3d, sizeof(g_lsfg_seen_ps_deko3d)}, "lsfg_seen_ps");
  if (!b.seen_ps)
    return false;
  plume::RenderGraphicsPipelineDesc desc;
  desc.pipelineLayout = s.utility_layout.get();
  desc.vertexShader = s.present_vs.get();
  desc.pixelShader = b.seen_ps.get();
  desc.primitiveTopology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
  desc.cullMode = plume::RenderCullMode::NONE;
  desc.renderTargetCount = 1;
  desc.renderTargetFormat[0] = plume::RenderFormat::R8G8B8A8_UNORM;
  plume::RenderBlendDesc &blend = desc.renderTargetBlend[0];
  blend.blendEnabled = true;  // the alpha alone: what is there times the source's
  blend.srcBlend = blend.srcBlendAlpha = plume::RenderBlend::ZERO;
  blend.dstBlend = plume::RenderBlend::ONE;
  blend.dstBlendAlpha = plume::RenderBlend::SRC_ALPHA;
  blend.blendOp = blend.blendOpAlpha = plume::RenderBlendOperation::ADD;
  blend.renderTargetWriteMask = uint8_t(plume::RenderColorWriteEnable::ALPHA);
  desc.depthTargetFormat = plume::RenderFormat::UNKNOWN;
  b.seen_pipeline = s.device->createGraphicsPipeline(desc);
  if (b.seen_pipeline)
    b.seen_pipeline->setName("lsfg seen through the 2D");
  return b.seen_pipeline != nullptr;
}

PresentImage BareSource(const lsfg_bare::From &from) {
  const PresentImage &last = g_bare.last;
  PresentImage image;
  image.texture = from.texture;
  image.layout = from.layout;
  image.descriptor = from.slot;
  image.width = from.width;
  image.height = from.height;
  image.source_width = last.source_width ? last.source_width : last.width;
  image.source_height = last.source_height ? last.source_height : last.height;
  image.gamma = last.gamma;
  image.unorm8 = from.unorm8;
  image.box = last.box;
  return image;
}

void BareTargetLocked(VideoState &s) {
  Bare &b = g_bare;
  plume::RenderCommandList *cmd = s.command_list;
  cmd->barriers(plume::RenderBarrierStage::GRAPHICS, plume::RenderTextureBarrier(b.texture[b.at].get(), plume::RenderTextureLayout::COLOR_WRITE));
  cmd->setFramebuffer(b.framebuffer[b.at].get());
}

bool TakeBareLocked(VideoState &s, const lsfg_bare::From &from, const char *&why) {
  Bare &b = g_bare;
  b.taken = false;
  if (b.failed || !b.out_w || !from.texture || from.slot == kInvalidDescriptor || !s.present_pipeline) {
    why = "its images could not be made";
    return false;
  }
  const PresentImage image = BareSource(from);
  if (!image.source_width || image.width < image.source_width || image.height < image.source_height) {
    why = "the target is smaller than the picture shown";
    return false;
  }
  if (image.gamma > 0.0f) {
    why = "a texture is shown in the frame's place";
    return false;
  }
  const uint32_t count = lsfg_present::HistoryTargets(b.out_w, b.out_h, DkImageFormat_RGBA8_Unorm) ? 3u : 4u;
  if ((b.width != b.out_w || b.height != b.out_h || b.count < count) && !MakeBareLocked(s, b.out_w, b.out_h, count)) {
    why = "its images could not be made";
    return false;
  }
  if (!Video::EnsureCommandListLocked()) {
    why = "no command list";
    return false;
  }
  static constinit gpu_profile::SiteLabel kLabel{"lsfg: the picture without the 2D"};
  gpu_profile::Mark(s, kLabel);
  plume::RenderCommandList *cmd = s.command_list;
  BareTargetLocked(s);
  b.plan = PlanScanOut(s, image, b.out_w, b.out_h);
  const plume::RenderViewport &vp = b.plan.fit.viewport;
  if (!(vp.x <= 0.0f && vp.y <= 0.0f && vp.x + vp.width >= float(b.out_w) && vp.y + vp.height >= float(b.out_h)))
    cmd->clearColor(0, plume::RenderColor(0.0f, 0.0f, 0.0f, 1.0f));
  RecordPlannedScanOut(s, image, b.plan);
  cmd->setFramebuffer(nullptr);
  b.ramp = g_gamma.uploaded;
  b.taken = true;
  return true;
}

bool SeenBareLocked(VideoState &s, const lsfg_bare::From &from) {
  Bare &b = g_bare;
  if (!b.taken || !from.texture || from.slot == kInvalidDescriptor)
    return false;
  if (!b.seen_pipeline && !MakeSeenPipelineLocked(s))
    return false;
  const PresentImage image = BareSource(from);
  if (image.width < image.source_width || image.height < image.source_height || !Video::EnsureCommandListLocked())
    return false;
  static constinit gpu_profile::SiteLabel kLabel{"lsfg: how much is seen through the 2D"};
  gpu_profile::Mark(s, kLabel);
  BareTargetLocked(s);
  ScanOutPlan plan = PlanScanOut(s, image, b.out_w, b.out_h);
  plan.pipeline = b.seen_pipeline.get();
  plan.lut = false;
  if (plan.push.sampler_index >= banjo::renut_gpu::kPresentRcasSampler)
    plan.push.sampler_index = UINT32_MAX;
  RecordPlannedScanOut(s, image, plan);
  s.command_list->setFramebuffer(nullptr);
  return true;
}

// Whether the frame goes on the screen as the picture taken from it did.
bool SamePlace(const ScanOutPlan &a, const ScanOutPlan &b) {
  const plume::RenderViewport &v = a.fit.viewport, &w = b.fit.viewport;
  const auto sharpened = [](const ScanOutPlan &p) { return p.push.sampler_index == banjo::renut_gpu::kPresentRcasSampler; };
  return v.x == w.x && v.y == w.y && v.width == w.width && v.height == w.height && a.fit.visible[0] == b.fit.visible[0] &&
         a.fit.visible[1] == b.fit.visible[1] && a.push.param0 == b.push.param0 && (a.push.param1 != 0.0f) == (b.push.param1 != 0.0f) &&
         sharpened(a) == sharpened(b);
}

struct BareWay {
  bool on = false;
  flat_picture::Step step;
  bool seen = false, still = false;
};
[[gnu::cold, gnu::noinline]] void ReportBareLocked(std::chrono::steady_clock::time_point now) {
  Bare &b = g_bare;
  if (b.line_at != std::chrono::steady_clock::time_point{} && b.frames)
    REXLOG_INFO("[lsfg 2D] last {:.0f} s: {} frames: {} with the 2D laid over ({} seen through, {} cut out; {} of them without any 2D), {} generated with their "
                "2D, {} of 2D alone shown as they are, {} the last picture again; {} generated pictures left out at a change",
                std::chrono::duration<double>(now - b.line_at).count(), b.frames, b.seen + b.cut, b.seen, b.cut, b.no_2d, b.whole, b.flat, b.again, b.hidden);
  b.frames = b.seen = b.cut = b.no_2d = b.whole = b.flat = b.again = b.hidden = 0;
  b.line_at = now;
}

// What becomes of the frame that is presented now. (The gamma ramp is prepared.)
BareWay BareWayLocked(VideoState &s, const PresentImage &image, uint32_t out_w, uint32_t out_h) {
  using flat_picture::Verdict;
  Bare &b = g_bare;
  BareWay way;
  const bool told = std::exchange(b.told, false);
  const bool taken = std::exchange(b.taken, false);
  b.generated = true;
  if (!KeepOn() || !lsfg_present::LaysOver()) {
    static bool said = false;
    if (KeepOn() && !std::exchange(said, true))
      REXLOG_INFO("[lsfg 2D] the 2D is generated with the rest: only the light form (renut_lsfg_light) can lay it over the picture");
    if (b.active) {  // switched off: one frame more, so that no picture without 2D is paired with one that has it
      way.on = true;
      way.step = b.feed.Next(Verdict::kUnknown, true);
      b.active = false;
      b.feed.Reset();
    }
    b.last = image;
    b.out_w = out_w, b.out_h = out_h;
    return way;
  }
  if (!b.active) {
    b.active = true;
    b.feed.Reset();
    (void)b.feed.Next(Verdict::kUnknown, true);  // (what the generator holds has the 2D in it)
  }
  way.on = true;
  // (Nothing said of it: the overlay alone was drawn anew, or this is the first frame.)
  lsfg_bare::Shown shown = told ? b.shown : lsfg_bare::Shown{.verdict = Verdict::kRepeat};
  Verdict verdict = shown.verdict;
  way.seen = shown.seen;
  const bool other = b.out_w != out_w || b.out_h != out_h;
  if (verdict == Verdict::kBare) {
    const char *why = !taken ? "no picture was taken" : other ? "another display" : nullptr;
    if (!why && (b.ramp != g_gamma.uploaded || !SamePlace(b.plan, PlanScanOut(s, image, out_w, out_h))))
      why = "shown in another way than the frame before (its gamma, size or place)";
    if (why)
      verdict = Verdict::kWhole, shown.why = why;
  }
  b.last = image;
  b.out_w = out_w, b.out_h = out_h;
  if (verdict == Verdict::kNo2d) {  // the frame is that picture; Renut's own menu and counter are laid over it like the game's 2D
    const lsfg_bare::From from{image.texture, image.layout, image.descriptor, image.width, image.height, image.unorm8};
    const char *why = nullptr;
    if (TakeBareLocked(s, from, why))
      way.seen = SeenOn();
    else
      verdict = Verdict::kWhole, shown.why = why;
    b.taken = false;
    b.no_2d += verdict == Verdict::kNo2d;
  }
  const bool as_today = REXCVAR_GET(renut_lsfg_flat_frames) == 1;
  way.step = b.feed.Next(verdict, as_today);
  way.still = verdict == Verdict::kFlat && !way.step.chain;
  way.seen = way.seen && way.step.bare;

  ++b.frames, ++b.number;
  b.hidden += way.step.chain && !way.step.shown;
  if (!way.step.chain)
    ++(verdict == Verdict::kFlat ? b.flat : b.again);
  else if (!way.step.bare)
    ++b.whole;
  else
    ++(way.seen ? b.seen : b.cut);
  const auto now = std::chrono::steady_clock::now();
  if (now - b.line_at >= std::chrono::seconds(10)) [[unlikely]]
    ReportBareLocked(now);
  // A line at each change of what is done, and why.
  const char *const what = !way.step.chain ? (verdict == Verdict::kFlat ? "2D alone: shown as it is" : b.said)
                           : way.step.bare ? (way.seen ? "the 2D laid over, seen through" : "the 2D laid over, cut out")
                                           : "generated with its 2D";
  if (what != b.said && (b.said_lines < 40 || now - b.said_at >= std::chrono::seconds(60))) [[unlikely]] {
    b.said = what, b.said_at = now, ++b.said_lines;
    REXLOG_INFO("[lsfg 2D] frame {}: {}{}{}{} ({})", b.number, what, shown.why && !way.seen ? " (" : "", shown.why && !way.seen ? shown.why : "",
                shown.why && !way.seen ? ")" : "", flat_picture::Name(verdict));
  }
  return way;
}
