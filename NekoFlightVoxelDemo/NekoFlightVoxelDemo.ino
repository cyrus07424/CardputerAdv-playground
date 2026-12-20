// NekoFlightVoxelDemo
// NekoFlightDemo (wireframe flat ground) + the voxel-space renderer of
// lewtheegg/voxel-flight (MIT): a front-to-back ray march over a height
// field, one vertical strip per screen column, tracked with a y-buffer,
// with slope shading and distance fog. The terrain itself is procedural
// value noise evaluated on demand (no heightmap RAM, endless world),
// and the same height function feeds GameWorld::gHeight()/gGrad(), so
// the flight physics, ground collision, bullets and missiles all see
// the mountains the player sees.
#include <Arduino.h>
#include <M5Cardputer.h>
#include <math.h>

namespace app_config {
constexpr double FMAX = 50000.0;
constexpr int GSCALE = 32;
constexpr int PMAX = 4;
constexpr double G = -9.8;
constexpr double DT = 0.1;
constexpr uint32_t FRAME_INTERVAL_MS = 33;
inline int display_width() { return M5Cardputer.Display.width(); }
inline int display_height() { return M5Cardputer.Display.height(); }
#define SCREEN_W display_width()
#define SCREEN_H display_height()
constexpr int16_t HUD_HEIGHT = 18;
constexpr int16_t FOOTER_Y = 124;
constexpr int16_t RETICLE_RADIUS = 8;
constexpr double CAMERA_SCALE = 42.0;
// Voxel renderer (see the voxel* functions below)
constexpr float VOXEL_VIEW_DIST = 42000.0f;  // ray-march far plane (world units)
constexpr float VOXEL_NEAR_DIST = 260.0f;    // first ray-march step
constexpr float VOXEL_STEP_GROWTH = 1.09f;   // geometric step growth per sample
constexpr int VOXEL_COLUMN_WIDTH = 2;        // px per ray column (1 = full res, slower)
constexpr float VOXEL_SEA_LEVEL = 150.0f;    // water surface height
constexpr float VOXEL_MAX_HEIGHT = 3400.0f;  // terrain height clamp
constexpr float VOXEL_FOG_START = 20000.0f;  // distance fog start
}

struct Vec3 {
  double x;
  double y;
  double z;

  Vec3() : x(0.0), y(0.0), z(0.0) {}
  Vec3(double ax, double ay, double az) : x(ax), y(ay), z(az) {}

  Vec3& set(double ax, double ay, double az) {
    x = ax;
    y = ay;
    z = az;
    return *this;
  }

  Vec3& set(const Vec3& other) {
    x = other.x;
    y = other.y;
    z = other.z;
    return *this;
  }

  Vec3& add(const Vec3& other) {
    x += other.x;
    y += other.y;
    z += other.z;
    return *this;
  }

  Vec3& setPlus(const Vec3& a, const Vec3& b) {
    x = a.x + b.x;
    y = a.y + b.y;
    z = a.z + b.z;
    return *this;
  }

  Vec3& addCons(const Vec3& a, double c) {
    x += a.x * c;
    y += a.y * c;
    z += a.z * c;
    return *this;
  }

  Vec3& sub(const Vec3& other) {
    x -= other.x;
    y -= other.y;
    z -= other.z;
    return *this;
  }

  Vec3& setMinus(const Vec3& a, const Vec3& b) {
    x = a.x - b.x;
    y = a.y - b.y;
    z = a.z - b.z;
    return *this;
  }

  Vec3& subCons(const Vec3& a, double c) {
    x -= a.x * c;
    y -= a.y * c;
    z -= a.z * c;
    return *this;
  }

  Vec3& cons(double c) {
    x *= c;
    y *= c;
    z *= c;
    return *this;
  }

  Vec3& consInv(double c) {
    if (fabs(c) < 1e-9) {
      return *this;
    }
    x /= c;
    y /= c;
    z /= c;
    return *this;
  }

  Vec3& setCons(const Vec3& a, double c) {
    x = a.x * c;
    y = a.y * c;
    z = a.z * c;
    return *this;
  }

  Vec3& setConsInv(const Vec3& a, double c) {
    if (fabs(c) < 1e-9) {
      x = y = z = 0.0;
      return *this;
    }
    x = a.x / c;
    y = a.y / c;
    z = a.z / c;
    return *this;
  }

  double abs2() const {
    return x * x + y * y + z * z;
  }

  double abs() const {
    return sqrt(abs2());
  }
};

class GameWorld;
class Plane;

class Wing {
 public:
  Vec3 pVel;
  Vec3 xVel;
  Vec3 yVel;
  Vec3 zVel;
  double mass;
  double sVal;
  Vec3 fVel;
  double aAngle;
  double bAngle;
  Vec3 vVel;
  double tVal;

  Vec3 m_ti;
  Vec3 m_ni;
  Vec3 m_vp;
  Vec3 m_vp2;
  Vec3 m_wx;
  Vec3 m_wy;
  Vec3 m_wz;
  Vec3 m_qx;
  Vec3 m_qy;
  Vec3 m_qz;

  Wing();
  void calc(Plane& plane, double ve, int no, bool boost);
};

class Bullet {
 public:
  Vec3 pVel;
  Vec3 opVel;
  Vec3 vVel;
  int use;
  int bom;

  Vec3 m_a;
  Vec3 m_b;
  Vec3 m_vv;

  Bullet();
  void move(GameWorld& world, Plane& plane);
};

class Missile {
 public:
  static constexpr int MOMAX = 50;

  Vec3 pVel;
  Vec3 opVel[MOMAX];
  Vec3 vpVel;
  Vec3 aVel;
  int use;
  int bom;
  int bomm;
  int count;
  int targetNo;

  Vec3 m_a0;

  Missile();
  void homing(GameWorld& world, Plane& plane);
  void calcMotor();
  void move(GameWorld& world, Plane& plane);
};

class Plane {
 public:
  static constexpr int BMAX = 20;
  static constexpr int MMMAX = 4;
  static constexpr int WMAX = 6;
  static constexpr int MAXT = 50;

  double cosa, cosb, cosc, sina, sinb, sinc;
  double y00, y01, y02;
  double y10, y11, y12;
  double y20, y21, y22;

  double my00, my01, my02;
  double my10, my11, my12;
  double my20, my21, my22;

  bool use;
  int no;
  Wing wing[WMAX];
  Vec3 pVel;
  Vec3 vpVel;
  Vec3 vVel;
  Vec3 gVel;
  Vec3 aVel;
  Vec3 vaVel;
  Vec3 gcVel;
  double height;
  double gHeightValue;
  double mass;
  Vec3 iMass;
  bool onGround;
  double aoa;

  Vec3 stickPos;
  Vec3 stickVel;
  double stickR;
  double stickA;
  int power;
  int throttle;
  bool boost;
  bool gunShoot;
  bool aamShoot;
  int level;
  int target;

  Bullet bullet[BMAX];
  int gunTarget;
  int targetSx;
  int targetSy;
  double targetDis;
  double gunTime;
  double gunX;
  double gunY;
  double gunVx;
  double gunVy;
  int gunTemp;
  bool heatWait;

  Missile aam[MMMAX];
  int aamTarget[MMMAX];

  Plane();
  void posInit();
  void checkTrans();
  void checkTransM(const Vec3& p);
  void change_w2l(const Vec3& pw, Vec3& pl) const;
  void change_l2w(const Vec3& pl, Vec3& pw) const;
  void change_mw2l(const Vec3& pw, Vec3& pl) const;
  void change_ml2w(const Vec3& pl, Vec3& pw) const;
  void lockCheck(GameWorld& world);
  void move(GameWorld& world, bool autof);
  void keyScan(GameWorld& world);
  void moveCalc(GameWorld& world);
  void autoFlight(GameWorld& world);
  void moveBullet(GameWorld& world);
  void moveAam(GameWorld& world);
};

struct ControlState {
  bool shoot = false;
  bool left = false;
  bool right = false;
  bool up = false;
  bool down = false;
  bool boost = false;
};

struct ProjectedPoint {
  int16_t x;
  int16_t y;
  double z;
  bool visible;
};

class GameWorld {
 public:
  Plane plane[app_config::PMAX];
  Vec3 camerapos;
  Vec3 ground_pos[app_config::GSCALE][app_config::GSCALE];
  Vec3 obj[20][3];
  bool obj_initialized;
  bool auto_flight;
  bool started;
  bool paused;
  int screen_width;
  int screen_height;
  int center_x;
  int center_y;
  ControlState control;
  bool prev_toggle_auto;
  uint32_t frame_counter;

  GameWorld();
  void init();
  void objInit();
  void update();
  void draw(M5Canvas& canvas);
  void clear(M5Canvas& canvas);
  void change3d(const Plane& plane_ref, const Vec3& sp, Vec3& cp) const;
  double gHeight(double px, double py) const;
  void gGrad(double px, double py, Vec3& p) const;
  void writeGround(M5Canvas& canvas);
  void writePlane(M5Canvas& canvas);
  void writeGun(M5Canvas& canvas, Plane& aplane);
  void writeAam(M5Canvas& canvas, Plane& aplane);
  void drawSline(M5Canvas& canvas, const Vec3& p0, const Vec3& p1, uint16_t color = TFT_WHITE);
  void drawBlined(M5Canvas& canvas, const Vec3& p0, const Vec3& p1);
  void drawBline(M5Canvas& canvas, const Vec3& p0, const Vec3& p1);
  void drawMline(M5Canvas& canvas, const Vec3& p0, const Vec3& p1);
  void drawAline(M5Canvas& canvas, const Vec3& p0, const Vec3& p1);
  void drawPoly(M5Canvas& canvas, const Vec3& p0, const Vec3& p1, const Vec3& p2);
  void fillBarc(M5Canvas& canvas, const Vec3& p);
};

M5Canvas g_canvas(&M5Cardputer.Display);
GameWorld g_world;
bool g_needs_redraw = true;
uint32_t g_last_frame_ms = 0;
bool g_prev_enter = false;

double rand_unit() {
  return static_cast<double>(random(0, 1000000L)) / 1000000.0;
}

bool contains_hid_key(const Keyboard_Class::KeysState& status, uint8_t key_code) {
  for (const auto key : status.hid_keys) {
    if (key == key_code) {
      return true;
    }
  }
  return false;
}

bool contains_char_key(const Keyboard_Class::KeysState& status, char key_code) {
  for (const auto key : status.word) {
    if (key == key_code) {
      return true;
    }
  }
  return false;
}

Wing::Wing()
    : mass(0.0),
      sVal(0.0),
      aAngle(0.0),
      bAngle(0.0),
      tVal(0.0) {}

Bullet::Bullet() : use(0), bom(0) {}

Missile::Missile()
    : use(-1),
      bom(0),
      bomm(0),
      count(0),
      targetNo(-1) {}

Plane::Plane()
    : cosa(0.0),
      cosb(0.0),
      cosc(0.0),
      sina(0.0),
      sinb(0.0),
      sinc(0.0),
      y00(0.0),
      y01(0.0),
      y02(0.0),
      y10(0.0),
      y11(0.0),
      y12(0.0),
      y20(0.0),
      y21(0.0),
      y22(0.0),
      my00(0.0),
      my01(0.0),
      my02(0.0),
      my10(0.0),
      my11(0.0),
      my12(0.0),
      my20(0.0),
      my21(0.0),
      my22(0.0),
      use(false),
      no(0),
      height(0.0),
      gHeightValue(0.0),
      mass(0.0),
      onGround(false),
      aoa(0.0),
      stickR(0.0),
      stickA(0.0),
      power(0),
      throttle(0),
      boost(false),
      gunShoot(false),
      aamShoot(false),
      level(0),
      target(-1),
      gunTarget(-1),
      targetSx(-1000),
      targetSy(0),
      targetDis(0.0),
      gunTime(1.0),
      gunX(0.0),
      gunY(0.0),
      gunVx(0.0),
      gunVy(0.0),
      gunTemp(0),
      heatWait(false) {
  posInit();
}

GameWorld::GameWorld()
    : obj_initialized(false),
      auto_flight(true),
      started(false),
      paused(false),
      screen_width(app_config::SCREEN_W),
      screen_height(app_config::SCREEN_H),
      center_x(app_config::SCREEN_W / 2),
      center_y(72),
      prev_toggle_auto(false),
      frame_counter(0) {}

void Plane::posInit() {
  pVel.x = (rand_unit() - 0.5) * 1000.0 - 8000.0;
  pVel.y = (rand_unit() - 0.5) * 1000.0 - 1100.0;
  pVel.z = 5000.0;
  gHeightValue = 0.0;
  height = 5000.0;
  vpVel.x = 200.0;
  vpVel.y = 0.0;
  vpVel.z = 0.0;
  aVel.set(0.0, 0.0, PI / 2.0);
  gVel.set(0.0, 0.0, 0.0);
  vaVel.set(0.0, 0.0, 0.0);
  vVel.set(0.0, 0.0, 0.0);
  power = 5;
  throttle = 5;
  heatWait = false;
  gunTemp = 0;
  gcVel.set(pVel);
  target = -2;
  onGround = false;
  gunX = 0.0;
  gunY = 100.0;
  gunVx = 0.0;
  gunVy = 0.0;
  boost = false;
  aoa = 0.0;
  stickPos.set(0.0, 0.0, 0.0);
  stickVel.set(0.0, 0.0, 0.0);
  stickR = 0.1;
  stickA = 0.1;
  gunTarget = -1;
  targetDis = 0.0;
  gunTime = 1.0;

  const double wa = 45.0 * PI / 180.0;

  wing[0].pVel.set(3.0, 0.1, 0.0);
  wing[0].xVel.set(cos(wa), -sin(wa), 0.0);
  wing[0].yVel.set(sin(wa), cos(wa), 0.0);
  wing[0].zVel.set(0.0, 0.0, 1.0);

  wing[1].pVel.set(-3.0, 0.1, 0.0);
  wing[1].xVel.set(cos(wa), sin(wa), 0.0);
  wing[1].yVel.set(-sin(wa), cos(wa), 0.0);
  wing[1].zVel.set(0.0, 0.0, 1.0);

  wing[2].pVel.set(0.0, -10.0, 2.0);
  wing[2].xVel.set(1.0, 0.0, 0.0);
  wing[2].yVel.set(0.0, 1.0, 0.0);
  wing[2].zVel.set(0.0, 0.0, 1.0);

  wing[3].pVel.set(0.0, -10.0, 0.0);
  wing[3].xVel.set(0.0, 0.0, 1.0);
  wing[3].yVel.set(0.0, 1.0, 0.0);
  wing[3].zVel.set(1.0, 0.0, 0.0);

  wing[4].pVel.set(5.0, 0.0, 0.0);
  wing[4].xVel.set(1.0, 0.0, 0.0);
  wing[4].yVel.set(0.0, 1.0, 0.0);
  wing[4].zVel.set(0.0, 0.0, 1.0);

  wing[5].pVel.set(-5.0, 0.0, 0.0);
  wing[5].xVel.set(1.0, 0.0, 0.0);
  wing[5].yVel.set(0.0, 1.0, 0.0);
  wing[5].zVel.set(0.0, 0.0, 1.0);

  wing[0].mass = 200.0;
  wing[1].mass = 200.0;
  wing[2].mass = 50.0;
  wing[3].mass = 50.0;
  wing[4].mass = 300.0;
  wing[5].mass = 300.0;

  wing[0].sVal = 30.0;
  wing[1].sVal = 30.0;
  wing[2].sVal = 2.0;
  wing[3].sVal = 2.0;
  wing[4].sVal = 0.0;
  wing[5].sVal = 0.0;

  wing[0].tVal = 0.1;
  wing[1].tVal = 0.1;
  wing[2].tVal = 0.1;
  wing[3].tVal = 0.1;
  wing[4].tVal = 1000.0;
  wing[5].tVal = 1000.0;

  mass = 0.0;
  iMass.set(1000.0, 1000.0, 4000.0);
  const double m_i = 1.0;
  for (int i = 0; i < WMAX; ++i) {
    mass += wing[i].mass;
    wing[i].aAngle = 0.0;
    wing[i].bAngle = 0.0;
    wing[i].vVel.set(0.0, 0.0, 1.0);
    iMass.x += wing[i].mass * (fabs(wing[i].pVel.x) + 1.0) * m_i * m_i;
    iMass.y += wing[i].mass * (fabs(wing[i].pVel.y) + 1.0) * m_i * m_i;
    iMass.z += wing[i].mass * (fabs(wing[i].pVel.z) + 1.0) * m_i * m_i;
  }

  for (int i = 0; i < BMAX; ++i) {
    bullet[i].use = 0;
    bullet[i].bom = 0;
  }
  for (int i = 0; i < MMMAX; ++i) {
    aam[i].use = -1;
    aam[i].bom = 0;
    aam[i].count = 0;
    aamTarget[i] = -1;
  }
}

void Plane::checkTrans() {
  const double x = aVel.x;
  sina = sin(x);
  cosa = cos(x);
  if (cosa < 1e-9 && cosa > 0.0) {
    cosa = 1e-9;
  }
  if (cosa > -1e-9 && cosa < 0.0) {
    cosa = -1e-9;
  }
  sinb = sin(aVel.y);
  cosb = cos(aVel.y);
  sinc = sin(aVel.z);
  cosc = cos(aVel.z);
  const double sasc = sina * sinc;
  const double sacc = sina * cosc;

  y00 = cosb * cosc - sasc * sinb;
  y01 = -cosb * sinc - sacc * sinb;
  y02 = -sinb * cosa;
  y10 = cosa * sinc;
  y11 = cosa * cosc;
  y12 = -sina;
  y20 = sinb * cosc + sasc * cosb;
  y21 = -sinb * sinc + sacc * cosb;
  y22 = cosb * cosa;
}

void Plane::checkTransM(const Vec3& p) {
  double mcosa = cos(p.x);
  const double msina = sin(p.x);
  if (mcosa < 1e-9 && mcosa > 0.0) {
    mcosa = 1e-9;
  }
  if (mcosa > -1e-9 && mcosa < 0.0) {
    mcosa = -1e-9;
  }
  const double msinb = sin(p.y);
  const double mcosb = cos(p.y);
  const double msinc = sin(p.z);
  const double mcosc = cos(p.z);
  const double msasc = msina * msinc;
  const double msacc = msina * mcosc;

  my00 = mcosb * mcosc - msasc * msinb;
  my01 = -mcosb * msinc - msacc * msinb;
  my02 = -msinb * mcosa;
  my10 = mcosa * msinc;
  my11 = mcosa * mcosc;
  my12 = -msina;
  my20 = msinb * mcosc + msasc * mcosb;
  my21 = -msinb * msinc + msacc * mcosb;
  my22 = mcosb * mcosa;
}

void Plane::change_w2l(const Vec3& pw, Vec3& pl) const {
  pl.x = pw.x * y00 + pw.y * y01 + pw.z * y02;
  pl.y = pw.x * y10 + pw.y * y11 + pw.z * y12;
  pl.z = pw.x * y20 + pw.y * y21 + pw.z * y22;
}

void Plane::change_l2w(const Vec3& pl, Vec3& pw) const {
  pw.x = pl.x * y00 + pl.y * y10 + pl.z * y20;
  pw.y = pl.x * y01 + pl.y * y11 + pl.z * y21;
  pw.z = pl.x * y02 + pl.y * y12 + pl.z * y22;
}

void Plane::change_mw2l(const Vec3& pw, Vec3& pl) const {
  pl.x = pw.x * my00 + pw.y * my01 + pw.z * my02;
  pl.y = pw.x * my10 + pw.y * my11 + pw.z * my12;
  pl.z = pw.x * my20 + pw.y * my21 + pw.z * my22;
}

void Plane::change_ml2w(const Vec3& pl, Vec3& pw) const {
  pw.x = pl.x * my00 + pl.y * my10 + pl.z * my20;
  pw.y = pl.x * my01 + pl.y * my11 + pl.z * my21;
  pw.z = pl.x * my02 + pl.y * my12 + pl.z * my22;
}

void Wing::calc(Plane& plane, double ve, int no, bool boost_active) {
  double ff = 0.0;
  fVel.set(0.0, 0.0, 0.0);

  m_vp.x = plane.vVel.x + pVel.y * plane.vaVel.z - pVel.z * plane.vaVel.y;
  m_vp.y = plane.vVel.y + pVel.z * plane.vaVel.x - pVel.x * plane.vaVel.z;
  m_vp.z = plane.vVel.z + pVel.x * plane.vaVel.y - pVel.y * plane.vaVel.x;

  double sinv = sin(bAngle);
  double cosv = cos(bAngle);

  m_qx.x = xVel.x * cosv - zVel.x * sinv;
  m_qx.y = xVel.y * cosv - zVel.y * sinv;
  m_qx.z = xVel.z * cosv - zVel.z * sinv;
  m_qy.set(yVel);
  m_qz.x = xVel.x * sinv + zVel.x * cosv;
  m_qz.y = xVel.y * sinv + zVel.y * cosv;
  m_qz.z = xVel.z * sinv + zVel.z * cosv;

  sinv = sin(aAngle);
  cosv = cos(aAngle);

  m_wx.set(m_qx);
  m_wy.x = m_qy.x * cosv - m_qz.x * sinv;
  m_wy.y = m_qy.y * cosv - m_qz.y * sinv;
  m_wy.z = m_qy.z * cosv - m_qz.z * sinv;
  m_wz.x = m_qy.x * sinv + m_qz.x * cosv;
  m_wz.y = m_qy.y * sinv + m_qz.y * cosv;
  m_wz.z = m_qy.z * sinv + m_qz.z * cosv;

  if (sVal > 0.0) {
    double vv = m_vp.abs();
    if (vv < 1e-6) {
      vv = 1e-6;
    }
    m_ti.setConsInv(m_vp, vv);

    const double dx = m_wx.x * m_vp.x + m_wx.y * m_vp.y + m_wx.z * m_vp.z;
    const double dy = m_wy.x * m_vp.x + m_wy.y * m_vp.y + m_wy.z * m_vp.z;
    const double dz = m_wz.x * m_vp.x + m_wz.y * m_vp.y + m_wz.z * m_vp.z;
    const double rr = sqrt(dx * dx + dy * dy);

    if (rr > 0.001) {
      m_vp2.x = (m_wx.x * dx + m_wy.x * dy) / rr;
      m_vp2.y = (m_wx.y * dx + m_wy.y * dy) / rr;
      m_vp2.z = (m_wx.z * dx + m_wy.z * dy) / rr;
    } else {
      m_vp2.x = m_wx.x * dx + m_wy.x * dy;
      m_vp2.y = m_wx.y * dx + m_wy.y * dy;
      m_vp2.z = m_wx.z * dx + m_wy.z * dy;
    }

    m_ni.x = m_wz.x * rr - m_vp2.x * dz;
    m_ni.y = m_wz.y * rr - m_vp2.y * dz;
    m_ni.z = m_wz.z * rr - m_vp2.z * dz;

    double ni_abs = m_ni.abs();
    if (ni_abs < 1e-6) {
      ni_abs = 1e-6;
    }
    m_ni.consInv(ni_abs);

    const double at = -atan2(dz, dy);
    if (no == 0) {
      plane.aoa = at;
    }

    double cl;
    double cd;
    if (fabs(at) < 0.4) {
      cl = at * 4.0;
      cd = at * at + 0.05;
    } else {
      cl = 0.0;
      cd = 0.4 * 0.4 + 0.05;
    }

    const double drag = 0.5 * ni_abs * ni_abs * cd * ve * sVal;
    const double lift = 0.5 * rr * rr * cl * ve * sVal;
    fVel.x = lift * m_ni.x - drag * m_ti.x;
    fVel.y = lift * m_ni.y - drag * m_ti.y;
    fVel.z = lift * m_ni.z - drag * m_ti.z;
  }

  if (tVal > 0.0) {
    if (boost_active) {
      ff = (5.0 * 10.0) / 0.9 * ve * 4.8 * tVal;
    } else {
      ff = plane.power / 0.9 * ve * 4.8 * tVal;
    }
    if (plane.height < 20.0) {
      ff *= (1.0 + (20.0 - plane.height) / 40.0);
    }
    fVel.addCons(m_wy, ff);
  }

  vVel.set(m_wy);
}

void Plane::lockCheck(GameWorld& world) {
  Vec3 a;
  Vec3 b;
  int nno[MMMAX];
  double dis[MMMAX];

  for (int m = 0; m < MMMAX; ++m) {
    dis[m] = 1e30;
    nno[m] = -1;
  }

  for (int m = 0; m < app_config::PMAX; ++m) {
    if (m == no || !world.plane[m].use) {
      continue;
    }

    a.setMinus(pVel, world.plane[m].pVel);
    const double near_dis = a.abs2();
    if (near_dis >= 1e8) {
      continue;
    }

    change_w2l(a, b);
    if (b.y <= 0.0 && sqrt(b.x * b.x + b.z * b.z) < -b.y * 0.24) {
      for (int m1 = 0; m1 < MMMAX; ++m1) {
        if (near_dis < dis[m1]) {
          for (int m2 = MMMAX - 1; m2 > m1; --m2) {
            dis[m2] = dis[m2 - 1];
            nno[m2] = nno[m2 - 1];
          }
          dis[m1] = near_dis;
          nno[m1] = m;
          break;
        }
      }
    }
  }

  for (int m1 = 1; m1 < 4; ++m1) {
    if (nno[m1] < 0) {
      nno[m1] = nno[0];
      dis[m1] = dis[0];
    }
  }

  for (int m1 = 4; m1 < MMMAX; ++m1) {
    nno[m1] = nno[m1 % 4];
    dis[m1] = dis[m1 % 4];
  }

  for (int m1 = 0; m1 < MMMAX; ++m1) {
    aamTarget[m1] = nno[m1];
  }

  gunTarget = nno[0];
  targetDis = dis[0] < 1e20 ? sqrt(dis[0]) : 0.0;
}

void Plane::move(GameWorld& world, bool autof) {
  checkTrans();
  lockCheck(world);

  if (no == 0 && !autof) {
    keyScan(world);
  } else {
    autoFlight(world);
  }

  moveCalc(world);
  moveBullet(world);
  moveAam(world);
}

void Plane::keyScan(GameWorld& world) {
  stickVel.set(0.0, 0.0, 0.0);
  boost = false;
  gunShoot = world.control.shoot;
  aamShoot = world.control.shoot;

  if (world.control.boost) {
    boost = true;
  }

  if (world.control.up) {
    stickVel.x = 1.0;
  }
  if (world.control.down) {
    stickVel.x = -1.0;
  }
  if (world.control.left) {
    stickVel.y = -1.0;
  }
  if (world.control.right) {
    stickVel.y = 1.0;
  }

  if (stickPos.z > 1.0) {
    stickPos.z = 1.0;
  }
  if (stickPos.z < -1.0) {
    stickPos.z = -1.0;
  }

  stickPos.addCons(stickVel, stickA);
  stickPos.subCons(stickPos, stickR);

  const double r = sqrt(stickPos.x * stickPos.x + stickPos.y * stickPos.y);
  if (r > 1.0) {
    stickPos.x /= r;
    stickPos.y /= r;
  }
}

void Plane::moveCalc(GameWorld& world) {
  Vec3 dm;

  targetSx = -1000;
  targetSy = 0;
  if (gunTarget >= 0 && world.plane[gunTarget].use) {
    world.change3d(*this, world.plane[gunTarget].pVel, dm);
    if (dm.x > 0.0 && dm.x < world.screen_width && dm.y > 0.0 && dm.y < world.screen_height) {
      targetSx = static_cast<int>(dm.x);
      targetSy = static_cast<int>(dm.y);
    }
  }

  gHeightValue = world.gHeight(pVel.x, pVel.y);
  height = pVel.z - gHeightValue;

  double ve;
  if (pVel.z < 5000.0) {
    ve = 0.12492 - 0.000008 * pVel.z;
  } else {
    ve = (0.12492 - 0.04) - 0.000002 * (pVel.z - 5000.0);
  }
  if (ve < 0.0) {
    ve = 0.0;
  }

  wing[0].aAngle = -stickPos.y * 1.5 / 180.0 * PI;
  wing[1].aAngle = stickPos.y * 1.5 / 180.0 * PI;
  wing[2].aAngle = -stickPos.x * 6.0 / 180.0 * PI;
  wing[3].aAngle = stickPos.z * 6.0 / 180.0 * PI;
  wing[0].bAngle = wing[1].bAngle = wing[2].bAngle = wing[3].bAngle = 0.0;
  wing[4].aAngle = wing[4].bAngle = 0.0;
  wing[5].aAngle = wing[5].bAngle = 0.0;

  change_w2l(vpVel, vVel);
  onGround = height < 5.0;

  Vec3 af;
  Vec3 am;
  af.set(0.0, 0.0, 0.0);
  am.set(0.0, 0.0, 0.0);

  aoa = 0.0;
  for (int m = 0; m < WMAX; ++m) {
    wing[m].calc(*this, ve, m, boost);
    af.x += (wing[m].fVel.x * y00 + wing[m].fVel.y * y10 + wing[m].fVel.z * y20);
    af.y += (wing[m].fVel.x * y01 + wing[m].fVel.y * y11 + wing[m].fVel.z * y21);
    af.z += (wing[m].fVel.x * y02 + wing[m].fVel.y * y12 + wing[m].fVel.z * y22) + wing[m].mass * app_config::G;
    am.x -= (wing[m].pVel.y * wing[m].fVel.z - wing[m].pVel.z * wing[m].fVel.y);
    am.y -= (wing[m].pVel.z * wing[m].fVel.x - wing[m].pVel.x * wing[m].fVel.z);
    am.z -= (wing[m].pVel.x * wing[m].fVel.y - wing[m].pVel.y * wing[m].fVel.x);
  }

  vaVel.x += am.x / iMass.x * app_config::DT;
  vaVel.y += am.y / iMass.y * app_config::DT;
  vaVel.z += am.z / iMass.z * app_config::DT;

  aVel.x += (vaVel.x * cosb + vaVel.z * sinb) * app_config::DT;
  aVel.y += (vaVel.y + (vaVel.x * sinb - vaVel.z * cosb) * sina / cosa) * app_config::DT;
  aVel.z += (-vaVel.x * sinb + vaVel.z * cosb) / cosa * app_config::DT;

  for (int q = 0; q < 3 && aVel.x >= PI / 2.0; ++q) {
    aVel.x = PI - aVel.x;
    aVel.y += PI;
    aVel.z += PI;
  }
  for (int q = 0; q < 3 && aVel.x < -PI / 2.0; ++q) {
    aVel.x = -PI - aVel.x;
    aVel.y += PI;
    aVel.z += PI;
  }
  for (int q = 0; q < 3 && aVel.y >= PI; ++q) {
    aVel.y -= PI * 2.0;
  }
  for (int q = 0; q < 3 && aVel.y < -PI; ++q) {
    aVel.y += PI * 2.0;
  }
  for (int q = 0; q < 3 && aVel.z >= PI * 2.0; ++q) {
    aVel.z -= PI * 2.0;
  }
  for (int q = 0; q < 3 && aVel.z < 0.0; ++q) {
    aVel.z += PI * 2.0;
  }

  gVel.setConsInv(af, mass);
  vpVel.x -= vpVel.x * vpVel.x * 0.00002;
  vpVel.y -= vpVel.y * vpVel.y * 0.00002;
  vpVel.z -= vpVel.z * vpVel.z * 0.00002;

  world.gGrad(pVel.x, pVel.y, dm);
  if (onGround) {
    gVel.x -= dm.x * 10.0;
    gVel.y -= dm.y * 10.0;
    const double vz = dm.x * vpVel.x + dm.y * vpVel.y;
    vpVel.z = vz;
  }

  if (boost) {
    gVel.x += (rand_unit() - 0.5) * 5.0;
    gVel.y += (rand_unit() - 0.5) * 5.0;
    gVel.z += (rand_unit() - 0.5) * 5.0;
  }

  vpVel.addCons(gVel, app_config::DT);
  pVel.addCons(vpVel, app_config::DT);

  if (height < 2.0) {
    pVel.z = gHeightValue + 2.0;
    height = 2.0;
    vpVel.z *= -0.1;
  }

  if (height < 5.0 &&
      (fabs(vpVel.z) > 50.0 || fabs(aVel.y) > 20.0 * PI / 180.0 || aVel.x > 10.0 * PI / 180.0)) {
    posInit();
  }
}

void Plane::autoFlight(GameWorld& world) {
  gunShoot = false;
  aamShoot = false;

  if (target < 0 || !world.plane[target].use) {
    return;
  }

  power = 4;
  throttle = power;
  stickPos.z = 0.0;

  if (level < 0) {
    level = 0;
  }

  Vec3 dm_p;
  Vec3 dm_a;
  dm_p.setMinus(pVel, world.plane[target].pVel);
  change_w2l(dm_p, dm_a);

  double mm = level >= 20 ? 1.0 : (level + 1) * 0.05;
  stickVel.x = 0.0;
  stickVel.y = 0.0;

  double m = sqrt(dm_a.x * dm_a.x + dm_a.z * dm_a.z);
  if (m < 1e-6) {
    m = 1e-6;
  }

  if (level > 8 && gunTime < 1.0) {
    power = world.plane[target].power;
  } else {
    power = 9;
  }

  if (dm_a.z < 0.0) {
    stickVel.x = dm_a.z / m * mm;
  }
  stickVel.y = -dm_a.x / m * mm * 0.4;

  if (stickVel.y > 1.0) {
    stickVel.y = 1.0;
  }
  if (stickVel.y < -1.0) {
    stickVel.y = -1.0;
  }

  stickPos.x += stickVel.x;
  stickPos.y += stickVel.y;
  if (stickPos.x > 1.0) {
    stickPos.x = 1.0;
  }
  if (stickPos.x < -1.0) {
    stickPos.x = -1.0;
  }
  if (stickPos.y > 1.0) {
    stickPos.y = 1.0;
  }
  if (stickPos.y < -1.0) {
    stickPos.y = -1.0;
  }

  if (height < 1000.0 || height + vpVel.z * 8.0 < 0.0) {
    stickPos.y = -aVel.y;
    if (fabs(aVel.y) < PI / 2.0) {
      stickPos.x = -1.0;
    } else {
      stickPos.x = 0.0;
    }
  }

  m = sqrt(stickPos.x * stickPos.x + stickPos.y * stickPos.y);
  if (m > mm) {
    stickPos.x *= mm / m;
    stickPos.y *= mm / m;
  }

  if (gunTarget == target && gunTime < 1.0) {
    if (!heatWait && gunTemp < MAXT - 1) {
      gunShoot = true;
    } else {
      heatWait = true;
    }
  }

  if (gunTemp < 2) {
    heatWait = false;
  }
  if (gunTarget == target) {
    aamShoot = true;
  }

  if (fabs(aoa) > 0.35) {
    stickPos.x = 0.0;
  }
}

void Plane::moveBullet(GameWorld& world) {
  Vec3 sc;
  Vec3 a;
  Vec3 b;
  Vec3 c;
  Vec3 dm;
  Vec3 oi;
  Vec3 ni;

  dm.set(gunX * 400.0 / 200.0, 400.0, gunY * 400.0 / 200.0);
  change_l2w(dm, oi);
  oi.add(vpVel);
  gunTime = 1.0;

  dm.set(8.0, 10.0, -2.0);
  change_l2w(dm, ni);

  if (gunTarget >= 0 && targetDis > 0.0) {
    gunTime = targetDis / (oi.abs() * 1.1);
  }
  if (gunTime > 1.0) {
    gunTime = 1.0;
  }

  gcVel.x = pVel.x + ni.x + (oi.x - gVel.x * gunTime) * gunTime;
  gcVel.y = pVel.y + ni.y + (oi.y - gVel.y * gunTime) * gunTime;
  gcVel.z = pVel.z + ni.z + (oi.z + (-9.8 - gVel.z) * gunTime / 2.0) * gunTime;

  world.change3d(*this, gcVel, sc);

  if (gunTarget >= 0) {
    c.set(world.plane[gunTarget].pVel);
    c.addCons(world.plane[gunTarget].vpVel, gunTime);
    world.change3d(*this, c, a);
    world.change3d(*this, world.plane[gunTarget].pVel, b);
    sc.x += b.x - a.x;
    sc.y += b.y - a.y;
  }

  if (targetSx > -1000) {
    double xx = targetSx - sc.x;
    double yy = targetSy - sc.y;
    double mm = sqrt(xx * xx + yy * yy);
    if (mm > 20.0) {
      xx = xx / mm * 20.0;
      yy = yy / mm * 20.0;
    }
    gunVx += xx;
    gunVy -= yy;
  } else {
    gunVx += (-gunX) * 0.08;
    gunVy += (20.0 - gunY) * 0.08;
  }
  gunX += gunVx * 100.0 / 300.0;
  gunY += gunVy * 100.0 / 300.0;
  gunVx -= gunVx * 0.3;
  gunVy -= gunVy * 0.3;

  const double y = gunY - 20.0;
  const double r = sqrt(gunX * gunX + gunY * gunY);
  if (r > 100.0) {
    const double x = gunX * 100.0 / r;
    const double yy = y * 100.0 / r;
    gunX = x;
    gunY = yy + 20.0;
    gunVx = 0.0;
    gunVy = 0.0;
  }

  for (int i = 0; i < BMAX; ++i) {
    if (bullet[i].use != 0) {
      bullet[i].move(world, *this);
    }
  }

  if (gunShoot && gunTemp++ < Plane::MAXT) {
    for (int i = 0; i < BMAX; ++i) {
      if (bullet[i].use == 0) {
        bullet[i].vVel.setPlus(vpVel, oi);
        const double aa = rand_unit();
        bullet[i].pVel.setPlus(pVel, ni);
        bullet[i].pVel.addCons(bullet[i].vVel, 0.1 * aa);
        bullet[i].opVel.set(bullet[i].pVel);
        bullet[i].bom = 0;
        bullet[i].use = 15;
        break;
      }
    }
  } else if (gunTemp > 0) {
    gunTemp--;
  }
}

void Plane::moveAam(GameWorld& world) {
  Vec3 dm;
  Vec3 ni;
  Vec3 oi;

  for (int k = 0; k < MMMAX; ++k) {
    if (aam[k].use > 0) {
      aam[k].move(world, *this);
    }
    if (aam[k].use == 0) {
      aam[k].use = -1;
    }
  }

  if (!aamShoot || targetDis <= 50.0) {
    return;
  }

  int k;
  for (k = 0; k < MMMAX; ++k) {
    if (aam[k].use < 0 && aamTarget[k] >= 0) {
      break;
    }
  }
  if (k == MMMAX) {
    return;
  }

  Missile& ap = aam[k];

  switch (k % 4) {
    case 0:
      dm.x = 6.0;
      dm.z = 1.0;
      break;
    case 1:
      dm.x = -6.0;
      dm.z = 1.0;
      break;
    case 2:
      dm.x = 6.0;
      dm.z = -1.0;
      break;
    default:
      dm.x = -6.0;
      dm.z = -1.0;
      break;
  }
  dm.y = 2.0;
  change_l2w(dm, ni);

  const double v3 = 5.0;
  const double vx = rand_unit() * v3;
  const double vy = rand_unit() * v3;
  switch (k % 4) {
    case 0:
      dm.x = vx;
      dm.z = vy;
      break;
    case 1:
      dm.x = -vx;
      dm.z = vy;
      break;
    case 2:
      dm.x = vx;
      dm.z = -vy;
      break;
    default:
      dm.x = -vx;
      dm.z = -vy;
      break;
  }
  dm.y = 40.0;
  change_l2w(dm, oi);

  ap.pVel.setPlus(pVel, ni);
  ap.vpVel.setPlus(vpVel, oi);

  switch (k % 4) {
    case 0:
      dm.x = 8.0;
      dm.z = 11.0;
      break;
    case 1:
      dm.x = -8.0;
      dm.z = 11.0;
      break;
    case 2:
      dm.x = 5.0;
      dm.z = 9.0;
      break;
    default:
      dm.x = -5.0;
      dm.z = 9.0;
      break;
  }
  dm.y = 50.0;
  change_l2w(dm, oi);
  const double v = oi.abs();
  ap.aVel.setConsInv(oi, v);
  ap.use = 100;
  ap.count = 0;
  ap.bom = 0;
  ap.targetNo = aamTarget[k];
}

void Bullet::move(GameWorld& world, Plane& plane) {
  vVel.z += app_config::G * app_config::DT;
  opVel.set(pVel);
  pVel.addCons(vVel, app_config::DT);
  use--;

  if (plane.gunTarget > -1) {
    m_a.setMinus(pVel, world.plane[plane.gunTarget].pVel);
    m_b.setMinus(opVel, world.plane[plane.gunTarget].pVel);
    m_vv.setCons(vVel, app_config::DT);

    const double v0 = m_vv.abs();
    const double l = m_a.abs() + m_b.abs();
    if (l < v0 * 1.05) {
      bom = 1;
      use = 10;
      m_vv.x = (m_a.x + m_b.x) / 2.0;
      m_vv.y = (m_a.y + m_b.y) / 2.0;
      m_vv.z = (m_a.z + m_b.z) / 2.0;
      double len = m_vv.abs();
      if (len < 1e-6) {
        len = 1e-6;
      }
      m_vv.consInv(len);
      vVel.addCons(m_vv, v0 / 0.1);
      vVel.cons(0.1);
    }
  }

  const double gh = world.gHeight(pVel.x, pVel.y);
  if (pVel.z < gh) {
    vVel.z = fabs(vVel.z);
    pVel.z = gh;
    vVel.x += (rand_unit() - 0.5) * 50.0;
    vVel.y += (rand_unit() - 0.5) * 50.0;
    vVel.x *= 0.5;
    vVel.y *= 0.5;
    vVel.z *= 0.1;
  }
}

void Missile::homing(GameWorld& world, Plane&) {
  if (targetNo >= 0 && use < 85) {
    double v = vpVel.abs();
    if (fabs(v) < 1.0) {
      v = 1.0;
    }

    Plane& tp = world.plane[targetNo];
    m_a0.setMinus(tp.pVel, pVel);
    double l = m_a0.abs();
    if (l < 0.001) {
      l = 0.001;
    }

    m_a0.setMinus(tp.vpVel, vpVel);
    const double m = m_a0.abs();
    double t0 = l / v * (1.0 - m / 801.0);
    if (t0 < 0.0) {
      t0 = 0.0;
    }
    if (t0 > 5.0) {
      t0 = 5.0;
    }

    m_a0.x = tp.pVel.x + tp.vpVel.x * t0 - (pVel.x + vpVel.x * t0);
    m_a0.y = tp.pVel.y + tp.vpVel.y * t0 - (pVel.y + vpVel.y * t0);
    m_a0.z = tp.pVel.z + tp.vpVel.z * t0 - (pVel.z + vpVel.z * t0);

    double tr = ((85) - use) * 0.02 + 0.5;
    if (tr > 0.1) {
      tr = 0.1;
    }
    if (tr < 1.0) {
      l = m_a0.abs();
      aVel.addCons(m_a0, l * tr * 10.0);
    } else {
      aVel.set(m_a0);
    }

    double a_abs = aVel.abs();
    if (a_abs < 1e-6) {
      a_abs = 1e-6;
    }
    aVel.consInv(a_abs);
  }
}

void Missile::calcMotor() {
  if (use < 95) {
    const double aa = 1.0 / 20.0;
    const double bb = 1.0 - aa;
    const double v = vpVel.abs();
    vpVel.x = aVel.x * v * aa + vpVel.x * bb;
    vpVel.y = aVel.y * v * aa + vpVel.y * bb;
    vpVel.z = aVel.z * v * aa + vpVel.z * bb;
    vpVel.addCons(aVel, 10.0);
  }
}

void Missile::move(GameWorld& world, Plane& plane) {
  if (bom > 0) {
    count = 0;
    bom--;
    if (bom < 0) {
      use = 0;
    }
    return;
  }

  vpVel.z += app_config::G * app_config::DT;
  homing(world, plane);
  calcMotor();
  opVel[use % MOMAX].set(pVel);
  pVel.addCons(vpVel, app_config::DT);
  use--;

  if (targetNo >= 0) {
    Plane& tp = world.plane[targetNo];
    m_a0.setMinus(pVel, tp.pVel);
    if (m_a0.abs() < 10.0) {
      bom = 10;
    }
  }

  const double gh = world.gHeight(pVel.x, pVel.y);
  if (pVel.z < gh) {
    bom = 10;
    pVel.z = gh + 3.0;
  }
  if (count < MOMAX) {
    count++;
  }
}


// =====================================================================
// Voxel terrain, after lewtheegg/voxel-flight.
//
// voxel-flight pre-generates a streaming 256x256 height+colour map.
// Here the same field is a pure function of (x, y): integer value noise
// in a few octaves, evaluated on demand. That keeps the renderer's
// per-sample cost to a handful of hash lookups, needs no map RAM and
// makes the world endless, while gHeight() below and the renderer are
// guaranteed to agree because they call the very same function.
// =====================================================================
// (A namespace is avoided on purpose: the Arduino builder inserts
// generated prototypes above the sketch, which mangles namespaced
// functions -- the same reason voxel-flight keeps structs in a header.)

inline uint32_t voxelHash2i(int32_t ix, int32_t iy) {
  uint32_t h = static_cast<uint32_t>(ix) * 374761393u +
               static_cast<uint32_t>(iy) * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}

// Lattice value in 0..1 (24-bit fraction)
inline float voxelLattice(int32_t ix, int32_t iy) {
  return static_cast<float>(voxelHash2i(ix, iy) >> 8) * (1.0f / 16777216.0f);
}

// Smooth value noise, continuous everywhere (this is what makes the
// voxel slopes smooth ramps instead of blocky steps, like the bilinear
// height interpolation in voxel-flight's renderer).
inline float voxelValueNoise(float x, float y) {
  const int32_t ix = static_cast<int32_t>(floorf(x));
  const int32_t iy = static_cast<int32_t>(floorf(y));
  const float fx = x - static_cast<float>(ix);
  const float fy = y - static_cast<float>(iy);
  const float sx = fx * fx * (3.0f - 2.0f * fx);
  const float sy = fy * fy * (3.0f - 2.0f * fy);
  const float a = voxelLattice(ix, iy);
  const float b = voxelLattice(ix + 1, iy);
  const float c = voxelLattice(ix, iy + 1);
  const float d = voxelLattice(ix + 1, iy + 1);
  return a + (b - a) * sx + (c - a) * sy + (a - b - c + d) * sx * sy;
}

inline float voxelFbm(float x, float y, int octaves) {
  float sum = 0.0f;
  float amp = 0.5f;
  float norm = 0.0f;
  for (int i = 0; i < octaves; ++i) {
    sum += amp * voxelValueNoise(x, y);
    norm += amp;
    x = x * 2.03f + 19.19f;
    y = y * 2.03f + 7.71f;
    amp *= 0.5f;
  }
  return sum / norm;  // 0..1
}

inline float voxelSmoothstep(float a, float b, float x) {
  float t = (x - a) / (b - a);
  t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
  return t * t * (3.0f - 2.0f * t);
}

// Raw terrain height (can be below sea level). World units match
// NekoFlight's: planes cruise at z = 5000, terrain stays under ~3400.
inline float voxelTerrainRaw(float x, float y) {
  const float continent = voxelFbm(x * (1.0f / 26000.0f), y * (1.0f / 26000.0f), 2);
  const float hills = voxelFbm(x * (1.0f / 5200.0f) + 13.7f, y * (1.0f / 5200.0f) + 7.3f, 3);
  const float mask = voxelSmoothstep(0.52f, 0.74f,
                                 voxelFbm(x * (1.0f / 34000.0f) + 41.2f, y * (1.0f / 34000.0f) + 3.9f, 1));
  float ridge = 0.0f;
  if (mask > 0.001f) {  // skip the mountain octaves over most of the map
    const float n1 = voxelValueNoise(x * (1.0f / 9000.0f) + 3.1f, y * (1.0f / 9000.0f) + 27.4f);
    const float n2 = voxelValueNoise(x * (1.0f / 3600.0f) + 9.4f, y * (1.0f / 3600.0f) + 1.6f);
    const float r1 = 1.0f - fabsf(2.0f * n1 - 1.0f);
    const float r2 = 1.0f - fabsf(2.0f * n2 - 1.0f);
    ridge = r1 * r1 * 0.75f + r2 * r2 * 0.25f;
  }
  float h = -650.0f + continent * 1500.0f + hills * 650.0f + mask * ridge * 2300.0f;
  if (h > app_config::VOXEL_MAX_HEIGHT) {
    h = app_config::VOXEL_MAX_HEIGHT;
  }
  return h;
}

// Surface height the physics and the renderer share: land, or the sea
// surface where the raw field dips below it.
inline float voxelTerrainHeight(float x, float y) {
  const float h = voxelTerrainRaw(x, y);
  return h < app_config::VOXEL_SEA_LEVEL ? app_config::VOXEL_SEA_LEVEL : h;
}

inline uint16_t voxelRgb565(int r, int g, int b) {
  return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// Material + shading + fog for one drawn strip segment, in the spirit
// of voxel-flight's material<<3|light map cells and its 16-level fog
// palette, but computed per segment (only where a strip is visible).
// slopeAlong: d(height)/d(distance) along the view ray at this sample.
inline uint16_t voxelTerrainColor(float raw, float surf, float wx, float wy,
                             float dist, float slopeAlong) {
  int r, g, b;
  if (raw < app_config::VOXEL_SEA_LEVEL) {
    const float depth = app_config::VOXEL_SEA_LEVEL - raw;
    if (depth > 260.0f) { r = 18; g = 62; b = 128; }   // deep water
    else { r = 36; g = 104; b = 168; }                 // shallow water
  } else if (surf < app_config::VOXEL_SEA_LEVEL + 70.0f) {
    r = 196; g = 180; b = 128;                         // sand shore
  } else {
    const float detail = voxelValueNoise(wx * (1.0f / 850.0f), wy * (1.0f / 850.0f));
    const float forest = voxelValueNoise(wx * (1.0f / 2600.0f) + 51.0f, wy * (1.0f / 2600.0f) + 23.0f);
    if (surf > 2450.0f + detail * 350.0f) {
      r = 232; g = 238; b = 244;                       // snow
    } else if (slopeAlong > 0.85f || slopeAlong < -0.85f || surf > 2050.0f) {
      r = 128; g = 124; b = 116;                       // rock: steep or high
    } else if (forest > 0.58f) {
      r = 34; g = 92; b = 44;                          // forest
    } else {
      r = 66 + static_cast<int>(detail * 36.0f);       // grassland
      g = 138 + static_cast<int>(detail * 30.0f);
      b = 58;
    }
  }
  // Slope shading: a slope rising away from the camera faces it and
  // catches the light; a falling slope turns away. Water stays flat-lit.
  float light = 1.0f;
  if (raw >= app_config::VOXEL_SEA_LEVEL) {
    light = 0.68f + slopeAlong * 0.5f;
    if (light < 0.38f) light = 0.38f;
    if (light > 1.12f) light = 1.12f;
  }
  r = static_cast<int>(r * light);
  g = static_cast<int>(g * light);
  b = static_cast<int>(b * light);
  // Distance fog towards the horizon colour (matches the sky gradient).
  const float fog = voxelSmoothstep(app_config::VOXEL_FOG_START, app_config::VOXEL_VIEW_DIST, dist);
  r += static_cast<int>((168 - r) * fog);
  g += static_cast<int>((198 - g) * fog);
  b += static_cast<int>((226 - b) * fog);
  if (r > 255) r = 255;
  if (g > 255) g = 255;
  if (b > 255) b = 255;
  return voxelRgb565(r, g, b);
}

// end of voxel terrain section

void GameWorld::init() {
  screen_width = M5Cardputer.Display.width();
  screen_height = M5Cardputer.Display.height();
  center_x = screen_width / 2;
  center_y = 72;
  objInit();

  for (int i = 0; i < app_config::PMAX; ++i) {
    plane[i].posInit();
    plane[i].no = i;
  }

  plane[0].target = 2;
  plane[1].target = 2;
  plane[2].target = 1;
  plane[3].target = 1;
  plane[0].use = true;
  plane[1].use = true;
  plane[2].use = true;
  plane[3].use = true;
  plane[0].level = 20;
  plane[1].level = 10;
  plane[2].level = 20;
  plane[3].level = 30;

  control = ControlState{};
  camerapos.set(plane[0].pVel);
  frame_counter = 0;
  started = true;
  paused = false;
}

void GameWorld::objInit() {
  if (obj_initialized) {
    return;
  }
  obj_initialized = true;

  obj[0][0].set(-0.0, -2.0, 0.0); obj[0][1].set(0.0, 4.0, 0.0); obj[0][2].set(6.0, -2.0, 0.0);
  obj[1][0].set(0.0, -3.0, 1.5); obj[1][1].set(2.0, -3.0, 0.0); obj[1][2].set(0.0, 8.0, 0.0);
  obj[2][0].set(2.0, 0.0, 0.0); obj[2][1].set(3.0, 0.0, -0.5); obj[2][2].set(3.5, 0.0, 0.0);
  obj[3][0].set(3.0, 0.0, 0.0); obj[3][1].set(3.0, -1.0, -1.5); obj[3][2].set(3.0, 0.0, -2.0);
  obj[4][0].set(3.0, -1.0, -2.0); obj[4][1].set(3.0, 2.0, -2.0); obj[4][2].set(3.5, 1.0, -2.5);
  obj[5][0].set(1.0, 0.0, -6.0); obj[5][1].set(2.0, 4.0, -6.0); obj[5][2].set(2.0, -2.0, 0.0);
  obj[6][0].set(3.0, 0.0, -6.0); obj[6][1].set(2.0, 4.0, -6.0); obj[6][2].set(2.0, -2.0, 0.0);
  obj[7][0].set(2.0, 1.0, 0.0); obj[7][1].set(2.0, -3.0, 4.0); obj[7][2].set(2.0, -3.0, -2.0);
  obj[8][0].set(1.0, 0.0, 0.0); obj[8][1].set(0.0, 0.0, -1.0); obj[8][2].set(0.0, 1.0, 0.0);
  obj[9][0].set(0.0, -2.0, 0.0); obj[9][1].set(0.0, 4.0, 0.0); obj[9][2].set(-6.0, -2.0, 0.0);
  obj[10][0].set(0.0, -3.0, 1.5); obj[10][1].set(-2.0, -3.0, 0.0); obj[10][2].set(0.0, 8.0, 0.0);
  obj[11][0].set(-2.0, 0.0, 0.0); obj[11][1].set(-3.0, 0.0, -0.5); obj[11][2].set(-3.5, 0.0, 0.0);
  obj[12][0].set(-3.0, 0.0, 0.0); obj[12][1].set(-3.0, -1.0, -1.5); obj[12][2].set(-3.0, 0.0, -2.0);
  obj[13][0].set(-3.0, -1.0, -2.0); obj[13][1].set(-3.0, 2.0, -2.0); obj[13][2].set(-3.5, 1.0, -2.5);
  obj[14][0].set(-1.0, 0.0, -6.0); obj[14][1].set(-2.0, 4.0, -6.0); obj[14][2].set(-2.0, -2.0, 0.0);
  obj[15][0].set(-3.0, 0.0, -6.0); obj[15][1].set(-2.0, 4.0, -6.0); obj[15][2].set(-2.0, -2.0, 0.0);
  obj[16][0].set(-2.0, 1.0, 0.0); obj[16][1].set(-2.0, -3.0, 4.0); obj[16][2].set(-2.0, -3.0, -2.0);
  obj[17][0].set(-1.0, 0.0, 0.0); obj[17][1].set(0.0, 0.0, -1.0); obj[17][2].set(0.0, 1.0, 0.0);
  obj[18][0].set(3.0, 0.0, -2.0); obj[18][1].set(3.0, 0.0, -1.5); obj[18][2].set(3.0, 7.0, -2.0);
}

void GameWorld::change3d(const Plane& plane_ref, const Vec3& sp, Vec3& cp) const {
  const double x = sp.x - camerapos.x;
  const double y = sp.y - camerapos.y;
  const double z = sp.z - camerapos.z;

  const double x1 = x * plane_ref.y00 + y * plane_ref.y01 + z * plane_ref.y02;
  const double y1 = x * plane_ref.y10 + y * plane_ref.y11 + z * plane_ref.y12;
  const double z1 = x * plane_ref.y20 + y * plane_ref.y21 + z * plane_ref.y22;

  if (y1 > 10.0) {
    const double perspective = app_config::CAMERA_SCALE / (y1 / 10.0);
    cp.x = x1 * perspective + center_x;
    cp.y = -z1 * perspective + center_y;
    cp.z = y1 * 10.0;
  } else {
    cp.x = -10000.0;
    cp.y = -10000.0;
    cp.z = 1.0;
  }
}

double GameWorld::gHeight(double px, double py) const {
  return static_cast<double>(voxelTerrainHeight(static_cast<float>(px),
                                                   static_cast<float>(py)));
}

void GameWorld::gGrad(double px, double py, Vec3& p) const {
  const double e = 250.0;
  p.x = (gHeight(px + e, py) - gHeight(px - e, py)) / (2.0 * e);
  p.y = (gHeight(px, py + e) - gHeight(px, py - e)) / (2.0 * e);
  p.z = 0.0;
}

void GameWorld::update() {
  if (!started || paused) {
    return;
  }

  if (control.shoot || control.left || control.right || control.up || control.down || control.boost) {
    auto_flight = false;
  }

  plane[0].move(*this, auto_flight);
  for (int i = 1; i < app_config::PMAX; ++i) {
    plane[i].move(*this, true);
  }
  camerapos.set(plane[0].pVel);
  frame_counter++;
}

void GameWorld::drawSline(M5Canvas& canvas, const Vec3& p0, const Vec3& p1, uint16_t color) {
  if (p0.x > -10000.0 && p0.x < 30000.0 && p0.y > -10000.0 && p0.y < 30000.0 &&
      p1.x > -10000.0 && p1.x < 30000.0 && p1.y > -10000.0 && p1.y < 30000.0) {
    canvas.drawLine(static_cast<int16_t>(p0.x), static_cast<int16_t>(p0.y),
                    static_cast<int16_t>(p1.x), static_cast<int16_t>(p1.y), color);
  }
}

void GameWorld::drawBlined(M5Canvas& canvas, const Vec3& p0, const Vec3& p1) {
  if (p0.x > -1000.0 && p1.x > -1000.0) {
    drawSline(canvas, p0, p1, TFT_YELLOW);
  }
}

void GameWorld::drawBline(M5Canvas& canvas, const Vec3& p0, const Vec3& p1) {
  if (p0.x > -1000.0 && p1.x > -1000.0) {
    drawSline(canvas, p0, p1, TFT_YELLOW);
    Vec3 a(p0.x + 1.0, p0.y, 0.0);
    Vec3 b(p1.x + 1.0, p1.y, 0.0);
    drawSline(canvas, a, b, TFT_YELLOW);
  }
}

void GameWorld::drawMline(M5Canvas& canvas, const Vec3& p0, const Vec3& p1) {
  if (p0.x > -1000.0 && p1.x > -1000.0) {
    drawSline(canvas, p0, p1, TFT_LIGHTGREY);
  }
}

void GameWorld::drawAline(M5Canvas& canvas, const Vec3& p0, const Vec3& p1) {
  if (p0.x > -1000.0 && p1.x > -1000.0) {
    drawSline(canvas, p0, p1, TFT_WHITE);
    Vec3 a(p0.x + 1.0, p0.y, 0.0);
    Vec3 b(p1.x + 1.0, p1.y, 0.0);
    drawSline(canvas, a, b, TFT_WHITE);
  }
}

void GameWorld::drawPoly(M5Canvas& canvas, const Vec3& p0, const Vec3& p1, const Vec3& p2) {
  drawSline(canvas, p0, p1);
  drawSline(canvas, p1, p2);
  drawSline(canvas, p2, p0);
}

void GameWorld::fillBarc(M5Canvas& canvas, const Vec3& p) {
  if (p.x >= -100.0) {
    int rr = static_cast<int>(2000.0 / p.z) + 2;
    if (rr > 40) {
      rr = 40;
    }
    canvas.fillCircle(static_cast<int16_t>(p.x), static_cast<int16_t>(p.y), rr / 2, TFT_ORANGE);
  }
}

void GameWorld::writeGround(M5Canvas& canvas) {
  // --- sky: vertical gradient, horizon colour = the fog colour ---
  {
    const int bands = 17;
    const int band_h = (screen_height + bands - 1) / bands;
    for (int i = 0; i < bands; ++i) {
      const int y = i * band_h;
      float t = static_cast<float>(y) / static_cast<float>(center_y);
      if (t > 1.0f) t = 1.0f;
      const int r = static_cast<int>(26 + (168 - 26) * t);
      const int g = static_cast<int>(54 + (198 - 54) * t);
      const int b = static_cast<int>(112 + (226 - 112) * t);
      canvas.fillRect(0, y, screen_width, band_h, voxelRgb565(r, g, b));
    }
  }

  const Plane& pl = plane[0];
  // Camera basis: the rows of the plane's rotation matrix are its
  // local axes in world space (right = row 0, forward = row 1, up =
  // row 2), the same matrix change3d() projects with.
  float hx = static_cast<float>(pl.y10);  // forward, horizontal part
  float hy = static_cast<float>(pl.y11);
  const float hl = sqrtf(hx * hx + hy * hy);
  if (hl < 0.15f) {
    return;  // pointing almost straight up/down: no stable horizon
  }
  hx /= hl;
  hy /= hl;
  float rx = static_cast<float>(pl.y00);  // right, horizontal part
  float ry = static_cast<float>(pl.y01);
  const float rl = sqrtf(rx * rx + ry * ry);
  if (rl < 0.15f) {
    rx = -hy;
    ry = hx;
  } else {
    rx /= rl;
    ry /= rl;
  }

  const float camx = static_cast<float>(camerapos.x);
  const float camy = static_cast<float>(camerapos.y);
  const float camz = static_cast<float>(camerapos.z);
  const float focal = static_cast<float>(app_config::CAMERA_SCALE * 10.0);
  const int cols = (screen_width + app_config::VOXEL_COLUMN_WIDTH - 1) /
                   app_config::VOXEL_COLUMN_WIDTH;

  // y-buffer: highest row already painted per column (voxel-flight's
  // ybuf). Front-to-back marching means a sample only draws the part
  // of its strip that pokes above everything nearer.
  static int16_t ybuf[240];
  for (int i = 0; i < cols; ++i) {
    ybuf[i] = static_cast<int16_t>(screen_height);
  }

  for (int ci = 0; ci < cols; ++ci) {
    const int sx = ci * app_config::VOXEL_COLUMN_WIDTH +
                   app_config::VOXEL_COLUMN_WIDTH / 2;
    const float k = (static_cast<float>(sx - center_x)) / focal;
    float prev_surf = 0.0f;
    float prev_dist = 0.0f;
    bool have_prev = false;
    float dist = app_config::VOXEL_NEAR_DIST;
    while (dist < app_config::VOXEL_VIEW_DIST) {
      const float wx = camx + hx * dist + rx * (dist * k);
      const float wy = camy + hy * dist + ry * (dist * k);
      const float raw = voxelTerrainRaw(wx, wy);
      const float surf = raw < app_config::VOXEL_SEA_LEVEL
                             ? app_config::VOXEL_SEA_LEVEL
                             : raw;
      // Exact projection of this ground point through the plane's own
      // matrix (identical maths to change3d), so pitch and roll tilt
      // the horizon exactly like the wireframe objects.
      const float dx = wx - camx;
      const float dy = wy - camy;
      const float dz = surf - camz;
      const float ly = dx * static_cast<float>(pl.y10) +
                       dy * static_cast<float>(pl.y11) +
                       dz * static_cast<float>(pl.y12);
      if (ly > 10.0f) {
        const float lz = dx * static_cast<float>(pl.y20) +
                         dy * static_cast<float>(pl.y21) +
                         dz * static_cast<float>(pl.y22);
        const int sy = center_y - static_cast<int>(lz * (focal / ly));
        if (sy < ybuf[ci]) {
          const int y0 = sy < 0 ? 0 : sy;
          float slope = 0.0f;
          if (have_prev && dist > prev_dist) {
            slope = (surf - prev_surf) / (dist - prev_dist);
          }
          const uint16_t col = voxelTerrainColor(raw, surf, wx, wy, dist, slope);
          canvas.fillRect(ci * app_config::VOXEL_COLUMN_WIDTH, y0,
                          app_config::VOXEL_COLUMN_WIDTH, ybuf[ci] - y0, col);
          ybuf[ci] = static_cast<int16_t>(y0);
          if (y0 == 0) {
            break;
          }
        }
      }
      prev_surf = surf;
      prev_dist = dist;
      have_prev = true;
      dist *= app_config::VOXEL_STEP_GROWTH;
    }
  }
}

void GameWorld::writeGun(M5Canvas& canvas, Plane& aplane) {
  Vec3 dm;
  Vec3 dm2;
  Vec3 cp;

  for (int j = 0; j < Plane::BMAX; ++j) {
    Bullet& bp = aplane.bullet[j];
    if (bp.use > 0) {
      dm.x = bp.pVel.x + bp.vVel.x * 0.005;
      dm.y = bp.pVel.y + bp.vVel.y * 0.005;
      dm.z = bp.pVel.z + bp.vVel.z * 0.005;
      change3d(plane[0], dm, cp);
      dm.x = bp.pVel.x + bp.vVel.x * 0.04;
      dm.y = bp.pVel.y + bp.vVel.y * 0.04;
      dm.z = bp.pVel.z + bp.vVel.z * 0.04;
      change3d(plane[0], dm, dm2);
      drawBline(canvas, cp, dm2);

      change3d(plane[0], bp.pVel, cp);
      dm.x = bp.pVel.x + bp.vVel.x * 0.05;
      dm.y = bp.pVel.y + bp.vVel.y * 0.05;
      dm.z = bp.pVel.z + bp.vVel.z * 0.05;
      change3d(plane[0], dm, dm2);
      drawBlined(canvas, cp, dm2);
    }

    if (bp.bom > 0) {
      change3d(plane[0], bp.opVel, cp);
      fillBarc(canvas, cp);
      bp.bom--;
    }
  }
}

void GameWorld::writeAam(M5Canvas& canvas, Plane& aplane) {
  Vec3 dm;
  Vec3 cp;

  for (int j = 0; j < Plane::MMMAX; ++j) {
    Missile& ap = aplane.aam[j];
    if (ap.use >= 0) {
      if (ap.bom <= 0) {
        dm.x = ap.pVel.x + ap.aVel.x * 4.0;
        dm.y = ap.pVel.y + ap.aVel.y * 4.0;
        dm.z = ap.pVel.z + ap.aVel.z * 4.0;
        change3d(plane[0], dm, cp);
        change3d(plane[0], ap.pVel, dm);
        drawAline(canvas, cp, dm);
      }

      int k = (ap.use + Missile::MOMAX + 1) % Missile::MOMAX;
      change3d(plane[0], ap.opVel[k], dm);
      for (int m = 0; m < ap.count; ++m) {
        change3d(plane[0], ap.opVel[k], cp);
        drawMline(canvas, dm, cp);
        k = (k + Missile::MOMAX + 1) % Missile::MOMAX;
        dm.set(cp);
      }
    }

    if (ap.bom > 0) {
      change3d(plane[0], ap.pVel, cp);
      fillBarc(canvas, cp);
    }
  }
}

void GameWorld::writePlane(M5Canvas& canvas) {
  Vec3 p0;
  Vec3 p1;
  Vec3 p2;
  Vec3 s0;
  Vec3 s1;
  Vec3 s2;

  for (int i = 0; i < app_config::PMAX; ++i) {
    if (!plane[i].use) {
      continue;
    }

    writeGun(canvas, plane[i]);
    writeAam(canvas, plane[i]);
    plane[0].checkTransM(plane[i].aVel);

    if (i != 0) {
      for (int j = 0; j < 19; ++j) {
        plane[0].change_ml2w(obj[j][0], p0);
        plane[0].change_ml2w(obj[j][1], p1);
        plane[0].change_ml2w(obj[j][2], p2);
        p0.add(plane[i].pVel);
        p1.add(plane[i].pVel);
        p2.add(plane[i].pVel);
        change3d(plane[0], p0, s0);
        change3d(plane[0], p1, s1);
        change3d(plane[0], p2, s2);
        drawPoly(canvas, s0, s1, s2);
      }
    }
  }
}

void draw_battery_status(M5Canvas& canvas, int16_t width) {
  const int battery_level = M5Cardputer.Power.getBatteryLevel();
  const int capped_level = battery_level < 0 ? 0 : (battery_level > 100 ? 100 : battery_level);
  const int icon_x = width - 22;
  const int icon_y = 2;
  const int icon_w = 14;
  const int icon_h = 7;
  const int fill_w = (icon_w - 4) * capped_level / 100;
  const uint16_t fill_color = capped_level > 20 ? TFT_GREENYELLOW : TFT_ORANGE;

  canvas.setTextColor(TFT_WHITE, TFT_BLACK);
  canvas.setCursor(width - 58, 0);
  canvas.printf("%3d%%", capped_level);
  canvas.drawRect(icon_x, icon_y, icon_w, icon_h, TFT_WHITE);
  canvas.fillRect(icon_x + icon_w, icon_y + 2, 2, icon_h - 4, TFT_WHITE);
  if (fill_w > 0) {
    canvas.fillRect(icon_x + 2, icon_y + 2, fill_w, icon_h - 4, fill_color);
  }
}

void GameWorld::clear(M5Canvas& canvas) {
  canvas.fillScreen(TFT_BLACK);
}

void draw_reticle(M5Canvas& canvas, const Plane& player, bool auto_flight) {
  const int cx = app_config::SCREEN_W / 2;
  const int cy = 70;
  canvas.drawCircle(cx, cy, app_config::RETICLE_RADIUS, TFT_DARKGREY);
  canvas.drawFastHLine(cx - 14, cy, 28, TFT_DARKGREY);
  canvas.drawFastVLine(cx, cy - 14, 28, TFT_DARKGREY);

  const int gun_x = cx + static_cast<int>(player.gunX * 0.18);
  const int gun_y = cy - static_cast<int>((player.gunY - 20.0) * 0.18);
  canvas.drawCircle(gun_x, gun_y, 4, auto_flight ? TFT_YELLOW : TFT_CYAN);

  if (player.targetSx > -1000) {
    canvas.drawRect(player.targetSx - 6, player.targetSy - 6, 12, 12, TFT_RED);
  }
}

void draw_hud(M5Canvas& canvas, const GameWorld& world) {
  const Plane& player = world.plane[0];
  canvas.setTextFont(1);
  canvas.setTextSize(1);
  canvas.setTextColor(TFT_GREEN, TFT_BLACK);
  canvas.setCursor(0, 0);
  canvas.print("NekoFlight VOXEL");
  draw_battery_status(canvas, canvas.width());

  canvas.setTextColor(world.auto_flight ? TFT_YELLOW : TFT_CYAN, TFT_BLACK);
  canvas.setCursor(0, 10);
  canvas.printf("%s SPD:%3d ALT:%4d",
                world.auto_flight ? "AUTO" : "MAN ",
                static_cast<int>(player.vpVel.abs()),
                static_cast<int>(player.height));

  canvas.setTextColor(TFT_WHITE, TFT_BLACK);
  canvas.setCursor(128, 10);
  canvas.printf("TGT:%4d", static_cast<int>(player.targetDis));

  canvas.setTextColor(player.gunTemp > Plane::MAXT * 3 / 4 ? TFT_ORANGE : TFT_WHITE, TFT_BLACK);
  canvas.setCursor(0, app_config::FOOTER_Y);
  canvas.printf("A fire  Enter auto  S boost  GUN %02d", player.gunTemp);
}

void GameWorld::draw(M5Canvas& canvas) {
  clear(canvas);
  plane[0].checkTrans();
  writeGround(canvas);
  writePlane(canvas);
  draw_reticle(canvas, plane[0], auto_flight);
  draw_hud(canvas, *this);
}

void update_controls() {
  const auto status = M5Cardputer.Keyboard.keysState();
  const bool up = contains_char_key(status, ';');
  const bool down = contains_char_key(status, '.');
  const bool left = contains_char_key(status, ',');
  const bool right = contains_char_key(status, '/');
  const bool shoot = contains_char_key(status, 'a') || contains_char_key(status, 'A');
  const bool boost = contains_char_key(status, 's') || contains_char_key(status, 'S');
  const bool toggle_auto = status.enter;

  g_world.control.up = up;
  g_world.control.down = down;
  g_world.control.left = left;
  g_world.control.right = right;
  g_world.control.shoot = shoot;
  g_world.control.boost = boost;

  if (toggle_auto && !g_prev_enter) {
    g_world.auto_flight = !g_world.auto_flight;
    g_needs_redraw = true;
  }
  g_prev_enter = toggle_auto;
}

void setup() {
  auto cfg = M5.config();
  cfg.serial_baudrate = 115200;
  cfg.clear_display = true;
  M5Cardputer.begin(cfg, true);

  randomSeed(static_cast<uint32_t>(micros()));

  M5Cardputer.Display.setRotation(1);
  M5Cardputer.Display.setTextFont(1);
  M5Cardputer.Display.setTextSize(1);

  g_canvas.setColorDepth(16);
  g_canvas.createSprite(M5Cardputer.Display.width(), M5Cardputer.Display.height());
  g_canvas.setTextFont(1);
  g_canvas.setTextSize(1);

  g_world.init();
  g_last_frame_ms = millis();
  Serial.println("Cardputer ADV NekoFlight Voxel started");
}

void loop() {
  M5Cardputer.update();
  update_controls();

  const uint32_t now = millis();
  if (now - g_last_frame_ms >= app_config::FRAME_INTERVAL_MS) {
    g_world.update();
    g_world.draw(g_canvas);
    M5Cardputer.Display.startWrite();
    g_canvas.pushSprite(&M5Cardputer.Display, 0, 0);
    M5Cardputer.Display.endWrite();
    g_last_frame_ms = now;
    g_needs_redraw = false;
  } else if (g_needs_redraw) {
    g_world.draw(g_canvas);
    M5Cardputer.Display.startWrite();
    g_canvas.pushSprite(&M5Cardputer.Display, 0, 0);
    M5Cardputer.Display.endWrite();
    g_needs_redraw = false;
  }
}
