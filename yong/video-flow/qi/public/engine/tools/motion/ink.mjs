// Deterministic hand-drawn motion helpers for illustrated scenes.
//
// Pure functions with no renderer dependency: Remotion, HyperFrames or a canvas
// page call them with the local time (or frame) and fixed inputs, so seeking to
// any moment always yields the same drawing. Nothing reads the wall clock,
// Math.random or call order.
//
//   seededRandom(seed)            xorshift32 generator, values in [0, 1)
//   mixSeed(a, b)                 combine an object seed with an index or step
//   boilStep(t, stepsPerSecond)   which "boil" step a time falls in (hand-drawn breathing)
//   inkStroke(points, options)    polyline -> closed polygon of a tapered, varying-width ink line
//   spring(t, damping, frequency) closed-form damped spring, 0 -> 1 with overshoot
//   reachTwoBone(...)             2D two-bone arm that points a hand at a target

export function seededRandom(seed) {
  let s = (seed | 0) ^ 0x5bd1e995;
  if (!s) s = 0x9e3779b9;
  return () => {
    s ^= s << 13; s ^= s >>> 17; s ^= s << 5;
    return (s >>> 0) / 4294967296;
  };
}

export function mixSeed(a, b) {
  let h = (Math.imul(a | 0, 374761393) + Math.imul(b | 0, 668265263)) | 0;
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  return (h ^ (h >>> 16)) | 0;
}

/** Step index for line boil: re-seed a drawing with mixSeed(seed, boilStep(t, 9)). */
export function boilStep(t, stepsPerSecond = 9) {
  if (!(stepsPerSecond > 0)) throw new RangeError('stepsPerSecond must be positive');
  return Math.floor(Math.max(0, t) * stepsPerSecond + 1e-9);
}

function smoothNoise(rand, count) {
  const values = Array.from({length: count + 2}, () => rand() * 2 - 1);
  return x => {
    const i = Math.max(0, Math.min(count, Math.floor(x)));
    const f = Math.min(1, Math.max(0, x - i)), u = f * f * (3 - 2 * f);
    return values[i] + (values[i + 1] - values[i]) * u;
  };
}

function resample(points, step) {
  const out = [points[0]];
  let carry = 0;
  for (let i = 1; i < points.length; i++) {
    const [ax, ay] = points[i - 1], [bx, by] = points[i];
    const d = Math.hypot(bx - ax, by - ay);
    if (!d) continue;
    let t = (step - carry) / d;
    while (t <= 1) { out.push([ax + (bx - ax) * t, ay + (by - ay) * t]); t += step / d; }
    carry = (carry + d) % step;
  }
  out.push(points[points.length - 1]);
  return out;
}

/**
 * Tapered ink line as a closed polygon (fill it; do not stroke it).
 * options: width (px, default 8), seed, wobble (px offset, default 2.2),
 * widthJitter (0..1, default 0.36), taper (fraction of length per end, default 0.12; 0 disables).
 */
export function inkStroke(points, {width = 8, seed = 1, wobble = 2.2, widthJitter = 0.36, taper = 0.12} = {}) {
  if (!Array.isArray(points) || points.length < 2) throw new TypeError('inkStroke needs at least two points');
  const rand = seededRandom(seed);
  const P = resample(points, 5);
  const cumulative = [0];
  for (let i = 1; i < P.length; i++) cumulative.push(cumulative[i - 1] + Math.hypot(P[i][0] - P[i - 1][0], P[i][1] - P[i - 1][1]));
  const length = cumulative[cumulative.length - 1];
  const offset = smoothNoise(rand, Math.ceil(length / 38) + 2), thickness = smoothNoise(rand, Math.ceil(length / 26) + 2);
  const left = [], right = [];
  for (let i = 0; i < P.length; i++) {
    const a = P[Math.max(0, i - 1)], b = P[Math.min(P.length - 1, i + 1)];
    let tx = b[0] - a[0], ty = b[1] - a[1];
    const tl = Math.hypot(tx, ty) || 1; tx /= tl; ty /= tl;
    const nx = -ty, ny = tx, s = cumulative[i], u = length ? s / length : 0;
    let k = 1;
    if (taper > 0) {
      const edge = Math.min(u, 1 - u) / taper;
      k = edge >= 1 ? 1 : 0.22 + 0.78 * Math.sin(edge * Math.PI / 2);
    }
    const half = width * (1 - widthJitter / 2 + widthJitter * (thickness(s / 26) * 0.5 + 0.5)) * k / 2;
    const shift = offset(s / 38) * wobble;
    const cx = P[i][0] + nx * shift, cy = P[i][1] + ny * shift;
    left.push([cx + nx * half, cy + ny * half]);
    right.push([cx - nx * half, cy - ny * half]);
  }
  return left.concat(right.reverse());
}

/** SVG path data for a polygon from inkStroke. */
export function polygonPath(polygon, digits = 2) {
  return polygon.map(([x, y], i) => `${i ? 'L' : 'M'}${x.toFixed(digits)} ${y.toFixed(digits)}`).join(' ') + ' Z';
}

/** Damped spring from 0 to 1. damping 0.35 is bouncy, 0.6 settles calmly; frequency in cycles per second. */
export function spring(t, damping = 0.42, frequency = 2.3) {
  if (t <= 0) return 0;
  const w = 2 * Math.PI * frequency;
  if (damping < 1) {
    const wd = w * Math.sqrt(1 - damping * damping);
    return 1 - Math.exp(-damping * w * t) * (Math.cos(wd * t) + (damping * w / wd) * Math.sin(wd * t));
  }
  return 1 - Math.exp(-w * t) * (1 + w * t);
}

/**
 * Two-bone arm (shoulder -> elbow -> hand) pointing at a target.
 * bend = 1 or -1 chooses the elbow side. Out-of-reach targets give a straight arm
 * aimed at the target; `reached` tells whether the hand lands on it.
 */
export function reachTwoBone(shoulder, target, upperLength, lowerLength, bend = 1) {
  const [sx, sy] = shoulder, [tx, ty] = target;
  const dx = tx - sx, dy = ty - sy, distance = Math.hypot(dx, dy);
  const minReach = Math.abs(upperLength - lowerLength) + 1e-6, maxReach = upperLength + lowerLength - 1e-6;
  const d = Math.max(minReach, Math.min(maxReach, distance));
  const base = Math.atan2(dy, dx);
  const cosA = (upperLength ** 2 + d * d - lowerLength ** 2) / (2 * upperLength * d);
  const shoulderAngle = base + bend * Math.acos(Math.max(-1, Math.min(1, cosA)));
  const elbow = [sx + Math.cos(shoulderAngle) * upperLength, sy + Math.sin(shoulderAngle) * upperLength];
  const handAngle = Math.atan2(sy + Math.sin(base) * d - elbow[1], sx + Math.cos(base) * d - elbow[0]);
  const hand = [elbow[0] + Math.cos(handAngle) * lowerLength, elbow[1] + Math.sin(handAngle) * lowerLength];
  return {elbow, hand, shoulderAngle, handAngle, reached: Math.abs(distance - d) < 1e-3};
}
