// Copyright 2026 Davide Faconti
// SPDX-License-Identifier: MPL-2.0
//
// U3 ACCEPTANCE GATE: cursor-anchored zoom must keep the world point under the
// cursor pixel-locked. Pick a pixel, unproject it to the ground point P under the
// cursor, zoomToCursor at that pixel, then re-project P and assert its NDC is
// unchanged (within 1e-3). Also assert no NaN near the nadir singularity.

#include <gtest/gtest.h>

#include <cmath>

#include "pj_scene3d_core/camera/camera.h"
#include "pj_scene3d_core/camera/camera_math.h"

using pj::scene3d::CameraState;
using pj::scene3d::OrbitCamera;
using pj::scene3d::Ray;
using pj::scene3d::rayPlane;
using pj::scene3d::TopDownOrthoCamera;
using pj::scene3d::unprojectRay;
using pj::scene3d::XYOrbitCamera;

namespace {
constexpr int kW = 800;
constexpr int kH = 600;
constexpr float kAspect = static_cast<float>(kW) / static_cast<float>(kH);

glm::vec2 pixelToNdc(glm::vec2 px) {
  return glm::vec2{2.0f * px.x / static_cast<float>(kW) - 1.0f, 1.0f - 2.0f * px.y / static_cast<float>(kH)};
}

// NDC.xy of a world point under the given view/proj (perspective divide).
glm::vec2 projectToNdc(const glm::vec3& p, const glm::mat4& view, const glm::mat4& proj) {
  const glm::vec4 clip = proj * view * glm::vec4(p, 1.0f);
  return glm::vec2{clip.x / clip.w, clip.y / clip.w};
}

// World point on the ground (z=0) under `pixel`, for the camera's current pose.
bool groundPointUnderPixel(const OrbitCamera& cam, glm::vec2 pixel, glm::vec3& out) {
  const glm::mat4 view = cam.viewMatrix();
  const glm::mat4 proj = cam.projMatrix(kAspect);
  const Ray ray = unprojectRay(pixel, kW, kH, view, proj);
  float t = 0.0f;
  if (!rayPlane(ray.origin, ray.dir, glm::vec3{0.0f}, glm::vec3{0.0f, 0.0f, 1.0f}, t) || t <= 0.0f) {
    return false;
  }
  out = ray.origin + t * ray.dir;
  return true;
}

OrbitCamera makeOffAxisCamera() {
  OrbitCamera cam;
  CameraState s;
  s.focal = glm::vec3{0.0f, 0.0f, 0.0f};
  s.radius = 10.0f;
  s.azimuth = 0.6f;
  s.elevation = 0.5f;  // eye above ground, looking down toward origin
  cam.adoptState(s);
  return cam;
}
}  // namespace

TEST(ZoomToCursor, CursorPointStaysPixelLockedZoomingIn) {
  for (const glm::vec2 pixel : {glm::vec2{520.0f, 300.0f}, glm::vec2{300.0f, 420.0f}, glm::vec2{640.0f, 180.0f}}) {
    OrbitCamera cam = makeOffAxisCamera();
    glm::vec3 p{};
    ASSERT_TRUE(groundPointUnderPixel(cam, pixel, p)) << "pixel sees the ground";
    const glm::vec2 ndc_before = pixelToNdc(pixel);

    cam.zoomToCursor(2.0f, pixel, kW, kH);  // zoom in two ticks

    const glm::vec2 ndc_after = projectToNdc(p, cam.viewMatrix(), cam.projMatrix(kAspect));
    EXPECT_NEAR(ndc_after.x, ndc_before.x, 1e-3f) << "pixel=(" << pixel.x << "," << pixel.y << ")";
    EXPECT_NEAR(ndc_after.y, ndc_before.y, 1e-3f) << "pixel=(" << pixel.x << "," << pixel.y << ")";
  }
}

TEST(ZoomToCursor, CursorPointStaysPixelLockedZoomingOut) {
  const glm::vec2 pixel{560.0f, 260.0f};
  OrbitCamera cam = makeOffAxisCamera();
  glm::vec3 p{};
  ASSERT_TRUE(groundPointUnderPixel(cam, pixel, p));
  const glm::vec2 ndc_before = pixelToNdc(pixel);

  cam.zoomToCursor(-3.0f, pixel, kW, kH);  // zoom out three ticks

  const glm::vec2 ndc_after = projectToNdc(p, cam.viewMatrix(), cam.projMatrix(kAspect));
  EXPECT_NEAR(ndc_after.x, ndc_before.x, 1e-3f);
  EXPECT_NEAR(ndc_after.y, ndc_before.y, 1e-3f);
}

TEST(ZoomToCursor, ZoomingInActuallyShrinksRadius) {
  const glm::vec2 pixel{520.0f, 300.0f};
  OrbitCamera cam = makeOffAxisCamera();
  const float before = cam.state().radius;
  cam.zoomToCursor(1.0f, pixel, kW, kH);
  EXPECT_LT(cam.state().radius, before);  // it's a real zoom, not just a pan
}

TEST(ZoomToCursor, NoNaNNearNadir) {
  OrbitCamera cam;
  CameraState s;
  s.focal = glm::vec3{0.0f};
  s.radius = 10.0f;
  s.azimuth = 0.0f;
  s.elevation = glm::radians(89.0f);  // looking almost straight down
  cam.adoptState(s);

  cam.zoomToCursor(1.0f, glm::vec2{400.0f, 300.0f}, kW, kH);  // center-ish, near nadir

  const CameraState r = cam.state();
  EXPECT_TRUE(std::isfinite(r.focal.x) && std::isfinite(r.focal.y) && std::isfinite(r.focal.z));
  EXPECT_TRUE(std::isfinite(r.radius));
  EXPECT_TRUE(std::isfinite(r.azimuth));
  EXPECT_TRUE(std::isfinite(r.elevation));
  EXPECT_GT(r.radius, 0.0f);
}

TEST(ZoomToCursorOrtho, CursorPointStaysPixelLocked) {
  // The ortho top-down branch keeps the ground point under the cursor fixed by
  // shifting the focal by the unproject delta. Exact and singularity-free.
  TopDownOrthoCamera cam;
  CameraState s = cam.state();
  s.focal = glm::vec3{2.0f, -1.0f, 0.0f};
  s.ortho_scale = 10.0f;
  s.azimuth = 0.3f;
  s.perspective = false;
  cam.adoptState(s);

  const glm::vec2 pixel{560.0f, 260.0f};
  const Ray ray = unprojectRay(pixel, kW, kH, cam.viewMatrix(), cam.projMatrix(kAspect));
  float t = 0.0f;
  ASSERT_TRUE(rayPlane(ray.origin, ray.dir, glm::vec3{0.0f}, glm::vec3{0.0f, 0.0f, 1.0f}, t));
  const glm::vec3 p = ray.origin + t * ray.dir;
  const glm::vec2 ndc_before = pixelToNdc(pixel);

  cam.zoomToCursor(2.0f, pixel, kW, kH);

  const glm::vec2 ndc_after = projectToNdc(p, cam.viewMatrix(), cam.projMatrix(kAspect));
  EXPECT_NEAR(ndc_after.x, ndc_before.x, 1e-3f);
  EXPECT_NEAR(ndc_after.y, ndc_before.y, 1e-3f);
}

TEST(ZoomToCursor, UpwardSkyPixelStaysFinite) {
  // A pixel toward the sky may miss the ground plane; the focal-plane fallback
  // (or, failing that, center zoom) keeps the result finite and shrinking — never
  // a NaN or runaway.
  OrbitCamera cam;
  CameraState s;
  s.focal = glm::vec3{0.0f};
  s.radius = 10.0f;
  s.azimuth = 0.0f;
  s.elevation = -0.5f;  // eye below the focal, looking up
  cam.adoptState(s);
  const float before = cam.state().radius;

  cam.zoomToCursor(1.0f, glm::vec2{400.0f, 50.0f}, kW, kH);  // a pixel toward the sky

  EXPECT_TRUE(std::isfinite(cam.state().radius));
  EXPECT_LE(cam.state().radius, before);  // a zoom-in shrinks (or holds) the radius, no blow-up
}

TEST(ZoomToCursor, HorizonGrazeDoesNotTeleport) {
  // Low elevation + a cursor just below the horizon makes the z=0 ground ray graze
  // the plane: t blows up to hundreds of metres. Without a hit-distance cap the
  // homothety flings the camera. The fix rejects the grazing ground hit and falls
  // through to the focal-plane anchor, keeping the move bounded (M.6).
  OrbitCamera cam;
  CameraState s;
  s.focal = glm::vec3{0.0f};
  s.radius = 10.0f;
  s.azimuth = 0.0f;
  s.elevation = glm::radians(3.0f);  // nearly horizontal — grazing geometry
  cam.adoptState(s);

  const glm::vec3 before = cam.position();
  // A pixel just above the screen centre → a ray grazing the ground ~48 m out,
  // far beyond max(sceneReach, 4*radius)=40 m: the ground hit must be rejected.
  cam.zoomToCursor(1.0f, glm::vec2{400.0f, 270.0f}, kW, kH);

  const float moved = glm::length(cam.position() - before);
  EXPECT_LT(moved, 0.5f * s.radius) << "grazing-horizon zoom teleported the camera";
  EXPECT_TRUE(std::isfinite(cam.position().x) && std::isfinite(cam.position().y));
}

TEST(ZoomToCursor, PreservesOrientationAtLargeCoordinates) {
  // "Follow a frame" parks the orbit pivot on the followed frame's world origin.
  // When the fixed frame is far away (UTM / GPS-scale coordinates, ~1e5..1e7 m)
  // the pivot sits at a magnitude where float32 has ~0.1..0.6 m of resolution. A
  // homothety about the cursor point CANNOT rotate the orbit, yet re-deriving
  // azimuth/elevation by differencing two ~1e6 eye/focal vectors injects rounding
  // noise that spuriously spins the view a fraction of a degree on every scroll
  // tick (measured ~1.9° per tick at focal 5e6). Pin orientation across a zoom at
  // a far pivot: the angles must hold and it must still be a real zoom-in.
  for (const float far_origin : {1.0e5f, 1.0e6f, 5.0e6f}) {
    OrbitCamera cam;
    CameraState s;
    s.focal = glm::vec3{far_origin, far_origin * 0.6f, 0.0f};
    s.radius = 8.0f;
    s.azimuth = 0.6f;
    s.elevation = 0.5f;
    cam.adoptState(s);
    const float az0 = cam.state().azimuth;
    const float el0 = cam.state().elevation;

    cam.zoomToCursor(1.0f, glm::vec2{520.0f, 300.0f}, kW, kH);

    EXPECT_NEAR(cam.state().azimuth, az0, 1e-4f) << "spurious yaw at focal " << far_origin;
    EXPECT_NEAR(cam.state().elevation, el0, 1e-4f) << "spurious pitch at focal " << far_origin;
    EXPECT_LT(cam.state().radius, s.radius) << "still a real zoom-in at focal " << far_origin;
  }
}

TEST(ZoomToCursor, CursorStaysPixelLockedWhenRadiusClamps) {
  // A very deep zoom-in drives s*radius below the near-plane radius floor (lo), so the
  // radius clamps. The pivot slide must use the EFFECTIVE (post-clamp) homothety factor
  // — otherwise the focal is slid for the unclamped radius and the point under the
  // cursor slips off the pointer exactly when the clamp bites. Regression guard for the
  // dropped setEyeFocal re-anchor (the old code re-anchored the focal after clamping).
  const glm::vec2 pixel{520.0f, 300.0f};
  OrbitCamera cam = makeOffAxisCamera();  // focal 0, radius 10, off-axis; no scene bounds
  glm::vec3 p{};
  ASSERT_TRUE(groundPointUnderPixel(cam, pixel, p));
  const glm::vec2 ndc_before = pixelToNdc(pixel);

  cam.zoomToCursor(60.0f, pixel, kW, kH);  // 60 ticks: s*10 ≈ 0.018 < lo, so radius clamps

  // The clamp must actually engage, else the test proves nothing. lo = 2*max(r*1e-2,1e-3)
  // = 0.2 for r=10, so a clamped radius lands at the floor, far above the unclamped 0.018.
  ASSERT_NEAR(cam.state().radius, 0.2f, 1e-3f) << "radius clamp did not engage";
  const glm::vec2 ndc_after = projectToNdc(p, cam.viewMatrix(), cam.projMatrix(kAspect));
  EXPECT_NEAR(ndc_after.x, ndc_before.x, 1e-3f) << "cursor point slipped when radius clamped";
  EXPECT_NEAR(ndc_after.y, ndc_before.y, 1e-3f) << "cursor point slipped when radius clamped";
}

TEST(ZoomToCursor, XYOrbitGroundLockPreservesOrientationAtLargeCoordinates) {
  // The ground-locked XYOrbit re-flattens its pivot to z=0 after the inherited zoom. If
  // that flatten re-derives the orbit angles from (eye − focal) — two ~1e6 vectors when
  // following a far frame — it resurrects the very spurious-spin the base fix removes.
  // Drive a cursor that misses the ground (so the focal-plane fallback lifts focal.z off
  // the floor and the flatten path actually fires) at UTM-scale coordinates, and assert
  // the heading/pitch hold and the pivot returns exactly to z=0.
  for (const float far_origin : {1.0e5f, 1.0e6f, 5.0e6f}) {
    XYOrbitCamera cam;
    CameraState s;
    s.focal = glm::vec3{far_origin, far_origin * 0.6f, 0.0f};
    s.radius = 8.0f;
    s.azimuth = 0.4f;
    s.elevation = glm::radians(20.0f);  // looking down at the floor
    cam.adoptState(s);
    const float az0 = cam.state().azimuth;
    const float el0 = cam.state().elevation;

    // A pixel near the top of the view aims above the horizon → the z=0 ground ray
    // misses, so zoomToCursor falls back to the focal-plane anchor (target.z != 0).
    cam.zoomToCursor(1.0f, glm::vec2{400.0f, 15.0f}, kW, kH);

    EXPECT_NEAR(cam.state().azimuth, az0, 1e-4f) << "XYOrbit heading spun at focal " << far_origin;
    EXPECT_NEAR(cam.state().elevation, el0, 1e-4f) << "XYOrbit pitch drifted at focal " << far_origin;
    EXPECT_NEAR(cam.state().focal.z, 0.0f, 1e-3f) << "XYOrbit pivot left the floor at focal " << far_origin;
  }
}

TEST(CameraRelativeView, EqualsAbsoluteViewAtZeroOrigin) {
  // viewMatrixRelativeTo({0,0,0}) must be the plain absolute viewMatrix() — the
  // camera-relative path is a no-op transformation when the origin is the world
  // origin, so existing (small-coordinate) scenes render bit-for-bit as before.
  OrbitCamera cam;
  CameraState s;
  s.focal = glm::vec3{1.0f, 2.0f, 3.0f};
  s.radius = 7.0f;
  s.azimuth = 0.3f;
  s.elevation = 0.4f;
  cam.adoptState(s);
  const glm::mat4 absolute = cam.viewMatrix();
  const glm::mat4 relative = cam.viewMatrixRelativeTo(glm::dvec3{0.0});
  for (int col = 0; col < 4; ++col) {
    for (int row = 0; row < 4; ++row) {
      EXPECT_NEAR(absolute[col][row], relative[col][row], 1e-5f) << "col=" << col << " row=" << row;
    }
  }
}

TEST(CameraRelativeView, FocalStaysPixelLockedZoomingAtLargeCoordinates) {
  // The render bug: a camera following a far frame sits at ~1e6, where the absolute
  // viewMatrix() loses the eye→geometry delta to float32 cancellation, so the whole
  // scene SWIMS on screen even during a pure radius change (the look-at point should
  // hold dead-centre but drifts 8..26 px). Rendering relative to the focal restores
  // an exact pixel lock at any scale. Project the focal (origin-relative, ~0) before
  // and after a pure zoom; its screen position must not move.
  for (const float far_origin : {1.0e5f, 1.0e6f, 5.0e6f}) {
    OrbitCamera cam;
    CameraState s;
    s.focal = glm::vec3{far_origin, far_origin * 0.6f, 3.0f};
    s.radius = 8.0f;
    s.azimuth = 0.6f;
    s.elevation = 0.5f;
    cam.adoptState(s);

    const glm::dvec3 origin = glm::dvec3(cam.state().focal);
    const glm::vec3 focal_rel = glm::vec3(glm::dvec3(cam.state().focal) - origin);  // ~0 by construction
    const glm::vec2 before = projectToNdc(focal_rel, cam.viewMatrixRelativeTo(origin), cam.projMatrix(kAspect));

    cam.zoom(4.0f);  // pure radius change; zoom() leaves the focal untouched

    const glm::vec3 focal_rel2 = glm::vec3(glm::dvec3(cam.state().focal) - origin);
    const glm::vec2 after = projectToNdc(focal_rel2, cam.viewMatrixRelativeTo(origin), cam.projMatrix(kAspect));

    EXPECT_NEAR(after.x, before.x, 1e-4f) << "scene swam horizontally at focal " << far_origin;
    EXPECT_NEAR(after.y, before.y, 1e-4f) << "scene swam vertically at focal " << far_origin;
  }
}

// Orbiting about a picked point keeps that point fixed on screen (and its distance to the
// eye), while the view angles change exactly as a plain rotate() would change them and the
// focal moves to the pivot's depth.
TEST(RotateAbout, PivotStaysPixelLockedAndAnglesMatchRotate) {
  const glm::vec3 pivot{3.0f, -2.0f, 1.5f};
  for (const glm::vec2 drag : {glm::vec2{40.0f, 0.0f}, glm::vec2{0.0f, -25.0f}, glm::vec2{-30.0f, 18.0f}}) {
    OrbitCamera cam = makeOffAxisCamera();
    OrbitCamera plain = makeOffAxisCamera();
    const glm::vec2 ndc_before = projectToNdc(pivot, cam.viewMatrix(), cam.projMatrix(kAspect));
    const float dist_before = glm::length(cam.position() - pivot);

    cam.rotateAbout(pivot, drag.x, drag.y);
    plain.rotate(drag.x, drag.y);

    const glm::vec2 ndc_after = projectToNdc(pivot, cam.viewMatrix(), cam.projMatrix(kAspect));
    EXPECT_NEAR(ndc_after.x, ndc_before.x, 1e-4f) << "drag=(" << drag.x << "," << drag.y << ")";
    EXPECT_NEAR(ndc_after.y, ndc_before.y, 1e-4f) << "drag=(" << drag.x << "," << drag.y << ")";
    EXPECT_NEAR(glm::length(cam.position() - pivot), dist_before, 1e-4f);
    EXPECT_NEAR(cam.state().azimuth, plain.state().azimuth, 1e-6f);
    EXPECT_NEAR(cam.state().elevation, plain.state().elevation, 1e-6f);
    // The focal moved to the pivot's depth: the pivot lies in the focal's view-facing plane.
    const glm::vec3 view_dir = glm::normalize(cam.position() - cam.state().focal);
    EXPECT_NEAR(glm::dot(cam.state().focal - pivot, view_dir), 0.0f, 1e-4f);
  }
}

TEST(RotateAbout, PivotAtFocalIsPlainRotate) {
  OrbitCamera cam = makeOffAxisCamera();
  OrbitCamera plain = makeOffAxisCamera();
  cam.rotateAbout(cam.state().focal, 35.0f, -12.0f);
  plain.rotate(35.0f, -12.0f);
  const glm::vec3 delta = cam.state().focal - plain.state().focal;
  EXPECT_NEAR(glm::length(delta), 0.0f, 1e-5f);
}

TEST(RotateAbout, XYOrbitKeepsItsGroundPivot) {
  XYOrbitCamera cam;
  cam.adoptState(makeOffAxisCamera().state());
  cam.rotateAbout(glm::vec3{3.0f, -2.0f, 1.5f}, 40.0f, 10.0f);
  EXPECT_NEAR(cam.state().focal.z, 0.0f, 1e-6f);
}

// A model hovering above the ground plane (an aircraft without terrain), seen from 40 m along
// the view's centre ray with the orbit focal `radius` from the eye on that same ray.
constexpr glm::vec3 kHoveringModel{0.0f, 0.0f, 30.0f};
constexpr glm::vec2 kCentrePixel{kW / 2.0f, kH / 2.0f};

OrbitCamera makeHoveringModelCamera(float radius) {
  OrbitCamera cam;
  pj::scene3d::AABB scene;
  scene.min = glm::vec3{-500.0f, -500.0f, 0.0f};
  scene.max = glm::vec3{500.0f, 500.0f, 30.0f};
  scene.valid = true;
  cam.setSceneBounds(scene);
  CameraState s;
  s.azimuth = 0.0f;
  s.elevation = glm::radians(30.0f);
  const glm::vec3 dir{std::cos(s.elevation), 0.0f, std::sin(s.elevation)};  // focal -> eye
  const glm::vec3 eye = kHoveringModel + 40.0f * dir;
  s.focal = eye - radius * dir;
  s.radius = radius;
  cam.adoptState(s);
  return cam;
}

// The near clipping distance of a perspective projection matrix.
float nearPlane(const OrbitCamera& cam) {
  const glm::mat4 proj = cam.projMatrix(kAspect);
  return proj[3][2] / (proj[2][2] - 1.0f);
}

// A surface point near a corner of a wide view reaches the near plane while still well
// away from the eye: the zoom must stop by its view depth, not its distance.
TEST(ZoomToCursor, OffAxisSurfaceUnderAWideViewStaysInFrontOfTheNearPlane) {
  constexpr int kWideW = 1600;
  constexpr int kWideH = 900;
  constexpr float kWideAspect = static_cast<float>(kWideW) / static_cast<float>(kWideH);
  OrbitCamera cam = makeHoveringModelCamera(40.0f);
  CameraState wide = cam.state();
  wide.fov_y = glm::radians(90.0f);
  cam.adoptState(wide);
  const glm::vec2 corner{8.0f, 8.0f};
  const Ray ray = unprojectRay(corner, kWideW, kWideH, cam.viewMatrix(), cam.projMatrix(kWideAspect));
  const glm::vec3 surface = cam.position() + 40.0f * glm::normalize(ray.dir);
  for (int tick = 0; tick < 120; ++tick) {
    cam.zoomToSurface(1.0f, surface, corner, kWideW, kWideH);
    const glm::mat4 proj = cam.projMatrix(kWideAspect);
    const float near_plane = proj[3][2] / (proj[2][2] - 1.0f);
    const float depth = -(cam.viewMatrix() * glm::vec4(surface, 1.0f)).z;
    ASSERT_GT(depth, near_plane) << "surface clipped at tick " << tick;
  }
}

// Orbiting about a model point moves the orbit centre onto it, so a far-off focal (left behind
// the model by earlier zooms) doesn't stay the centre of later rotations and zooms.
TEST(RotateAbout, RecentresTheOrbitOnThePivot) {
  OrbitCamera cam = makeHoveringModelCamera(200.0f);  // focal 160 m behind the model
  const glm::vec2 ndc_before = projectToNdc(kHoveringModel, cam.viewMatrix(), cam.projMatrix(kAspect));
  cam.rotateAbout(kHoveringModel, 30.0f, 10.0f);
  EXPECT_LT(glm::length(cam.state().focal - kHoveringModel), 1e-2f);
  EXPECT_NEAR(cam.state().radius, 40.0f, 1e-2f);
  const glm::vec2 ndc_after = projectToNdc(kHoveringModel, cam.viewMatrix(), cam.projMatrix(kAspect));
  EXPECT_NEAR(ndc_after.x, ndc_before.x, 1e-4f);
  EXPECT_NEAR(ndc_after.y, ndc_before.y, 1e-4f);
}

// Scrolling with the cursor on a model zooms towards the model, not towards the ground plane
// behind it, so the camera gets close and the model never falls in front of the near plane,
// however long the scroll goes on.
TEST(ZoomToCursor, OnAHoveringModelGetsCloseWithoutClippingIt) {
  OrbitCamera cam = makeHoveringModelCamera(40.0f);  // focal on the model
  for (int tick = 0; tick < 120; ++tick) {
    cam.zoomToSurface(1.0f, kHoveringModel, kCentrePixel, kW, kH);  // the depth-picked point
    const float distance = glm::length(cam.position() - kHoveringModel);
    ASSERT_GT(distance, nearPlane(cam)) << "model clipped at tick " << tick;
  }
  EXPECT_LT(glm::length(cam.position() - kHoveringModel), 1.0f);
}
