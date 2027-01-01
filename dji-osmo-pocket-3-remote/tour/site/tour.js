// The tour: what each chapter does, and the clock, arrow and camera moves that play it.
import { MODE, startRemote } from './remote.js'
import { makeStage } from './scene.js'

const PICTURE_EVERY = 0.1           // s: how often the remote's picture changes
const PHOTOS = 50
const TOP_TURN = 85                 // degrees a second at a full push and 100%
const STEP = 1 / 60
const ease = t => t < 0.5 ? 4 * t * t * t : 1 - (-2 * t + 2) ** 3 / 2
const settle = t => 1 - (1 - t) ** 4
const linear = t => t

const query = new URLSearchParams(location.search)
await document.fonts.load('600 54px "Instrument Sans"').catch(() => {})
const stage = await makeStage(document.querySelector('canvas'))
const { world } = stage

let finger = [0, 0]
let remote, chapter = 0, script = [], tweens = new Map(), clock = 0, paused = false, touring = false, ended = true, generation = 0
const hand = { rx: 0.1, ry: -0.4, rz: 0, sway: 1 }
const pocket = { x: 20, z: -14, ry: 0.9 }
const view = { shiftX: 0, shiftY: 0, distance: 14, fx: 0, fy: 0, words: 1, names: 0 }
const film = { out: 0, shown: 0 }
const lens = { yaw: 0, pitch: 0, zoom: 1, ev: 0 }
const sky = { time: 0, day: 0.18, rate: 1 }
const push = { x: 0, y: 0, vx: 0, vy: 0 }
const keys = { ai: 0, boot: 0 }
const arrow = { from: null, to: null, t: 1, shown: 0, press: 0, held: 0, ripple: 1 }
const state = { tracking: false, tilting: null, clean: query.has('clean'), taken: 0, shots: [], frame: 0 }

// MARK: - Time

// Moves numbers on `what` over `seconds`, and gives the seconds so that a script can wait for them.
function go(what, to, seconds = 1, curve = ease) {
  for (const [name, value] of Object.entries(to)) {
    if (!tweens.has(what)) tweens.set(what, {})
    tweens.get(what)[name] = { from: what[name], to: value, t: 0, seconds, curve }
  }
  return seconds
}
const still = (what, name) => { delete tweens.get(what)?.[name] }
// Scripts are generators that yield the seconds to wait.
const spawn = generator => { script.push({ generator, wait: 0 }); return generator }
function runScripts(dt) {
  for (const s of [...script]) {
    s.wait -= dt
    while (s.wait <= 1e-9) {
      const { value, done } = s.generator.next()
      if (done) { script = script.filter(other => other !== s); break }
      s.wait += Math.max(value ?? 0, 0) || 1e-6
    }
  }
}

// MARK: - The arrow

const KEY_AT = { ai: [1.22, 2.24, 0], boot: [-1.33, -2.24, -0.085] }
const onScreen = (x, y) => [(x / 480 - 0.5) * 3.88, (0.5 - y / 480) * 3.88, 0.705]
const place = at => stage.project(...(typeof at === 'string' ? KEY_AT[at] : onScreen(...at)))
function* point(at, seconds = 0.7) {
  arrow.from = arrow.to ?? null
  arrow.to = at
  arrow.t = arrow.from ? 0 : 1
  if (arrow.from) go(arrow, { t: 1 }, seconds)
  go(arrow, { shown: 1 }, 0.3)
  yield arrow.from ? seconds : 0.45
}
function* hide() { yield go(arrow, { shown: 0 }, 0.3) }
function down() { go(arrow, { press: 1 }, 0.08, settle); arrow.ripple = 0; go(arrow, { ripple: 1 }, 0.55, linear) }
function up() { go(arrow, { press: 0 }, 0.22, settle) }
function* tap(x, y, seconds = 0.6) {
  yield* point([x, y], seconds)
  yield 0.12
  down()
  finger = [x, y]
  remote.finger(x, y, true)
  yield 0.13
  remote.finger(x, y, false)
  up()
  yield 0.25
}
function* pressAI(hold = 0) {
  down()
  go(keys, { ai: 1 }, 0.07, settle)
  remote.ai(true)
  if (hold) { arrow.held = 0.001; go(arrow, { held: 1 }, 0.5, linear) }
  yield hold || 0.14
  remote.ai(false)
  arrow.held = 0
  go(keys, { ai: 0 }, 0.2, settle)
  up()
  yield 0.3
}
function* pressBoot() {
  down()
  go(keys, { boot: 1 }, 0.07, settle)
  yield 0.14
  remote.boot()
  go(keys, { boot: 0 }, 0.2, settle)
  up()
  yield 0.3
}
// Puts a finger down and drags it through the points: [x, y, seconds to get there, seconds to stay].
function* drag(points, lift = true) {
  const [[x0, y0], ...rest] = points
  yield* point([x0, y0], 0.6)
  yield 0.1
  const at = { x: x0, y: y0 }
  arrow.to = [x0, y0]
  arrow.t = 1
  down()
  finger = [x0, y0]
  remote.finger(x0, y0, true)
  yield 0.12
  for (const [x, y, seconds, stay = 0] of rest) {
    go(at, { x, y }, seconds)
    for (let t = 0; t < seconds + stay; t += STEP) {
      arrow.to = [at.x, at.y]
      finger = [at.x, at.y]
      remote.finger(at.x, at.y, true)
      yield STEP
    }
  }
  if (!lift) return at
  remote.finger(at.x, at.y, false)
  up()
  yield 0.2
}

// MARK: - Names of the parts

// Where the line starts on the part, where the words go, and which end of the words it meets, in the remote's centimetres.
const NAMES = {
  'AI button': [[1.22, 2.24, 0], [2.9, 1.9, 0], 1],
  'Touchscreen': [[1.75, -0.6, 0.7], [2.9, -0.6, 0], 1],
  'Settings button': [[-1.33, -2.2, 0], [-2.75, -1.9, 0], -1],
  'USB-C': [[0, -2.2, 0], [0, -2.75, 0], 0],
  'Power': [[1.33, -2.2, 0], [2.75, -1.9, 0], 1],
  'Live picture': [[1.1, 1.1, 0.7], [2.75, 1.5, 0], 1],
  'Turn around': [[1.68, 0.23, 0.7], [2.75, 0.23, 0], 1],
  'Shutter': [[1.41, -1, 0.7], [2.75, -1, 0], 1],
  'Center': [[-1.68, 0.23, 0.7], [-2.75, 0.23, 0], -1],
  'Menu': [[-1.41, -1, 0.7], [-2.75, -1, 0], -1],
  'Joystick': [[0, -1.4, 0.7], [0, -2.75, 0], 0],
}
const names = Object.fromEntries(Object.keys(NAMES).map(name => [name, { shown: 0 }]))
function* name(list, stay) {
  for (const n of list) { go(names[n], { shown: 1 }, 0.5, settle); yield 0.28 }
  yield stay
  for (const n of list) go(names[n], { shown: 0 }, 0.35)
  yield 0.35
}

function photoTaken(taken, total) {
  if (total !== PHOTOS) return
  state.taken = taken
  sky.day = 0.1 + 0.9 * (taken - 1) / (PHOTOS - 1)
  state.shots.push({ time: sky.time, day: sky.day, boat: world.boatYaw })
}

// MARK: - What the remote asks of the camera

function heard(what, a, b) {
  if (what === 'steer') { push.x = a; push.y = b }
  else if (what === 'photo') photoTaken(a, b)
  else if (what === 'center' || what === 'turn') {
    push.vx = push.vy = 0
    go(lens, { yaw: what === 'center' ? 0 : lens.yaw + 180, pitch: 0 }, what === 'center' ? 0.9 : 1.5)
  }
  else if (what === 'zoom') go(lens, { zoom: a }, 0.25, settle)
  else if (what === 'exposure') go(lens, { ev: a }, 0.25, settle)
  else if (what === 'track') { state.tracking = true; still(lens, 'yaw') }
  else if (what === 'untrack') state.tracking = false
  else if (what === 'panorama') spawn(function* () {
    yield go(lens, { yaw: -80 }, 0.7)
    yield go(lens, { yaw: 80 }, 2.7, t => t)
    go(lens, { yaw: 0 }, 0.9)
  }())
  else if (what === 'mode' && a !== MODE.photo && a !== MODE.video) go(lens, { zoom: 1 }, 0.5)
  else if (what === 'run' && !a) sky.rate = 1
}
const aimWorld = () => world.aim(lens.yaw, lens.pitch, lens.zoom, lens.ev)

// MARK: - Chapters

const STICK = [240, 362], SHUTTER = [414, 364], MENU = [66, 364], BACK = [50, 48]
const MODE_AT = { video: 142, photo: 216, slow: 290, timelapse: 364, panorama: 438 }
const SIDE = { x: 7.3, z: -14, ry: 0.72 }, AWAY = { x: 20, z: -14, ry: 0.9 }
// Poses of the remote, and what the view is on: a point on the remote, and how far off.
const FRONT = { rx: 0.05, ry: -0.2, rz: 0 }
const FLAT = { rx: 0.02, ry: -0.06, rz: 0 }
const OVER = { rx: 0.66, ry: -0.34, rz: 0.04 }
const UNDER = { rx: -0.6, ry: 0.3, rz: 0.03 }
const WHOLE = { fx: 0, fy: 0, distance: 14.5 }
const SCREEN = { fx: 0, fy: 0, distance: 10.8 }
const PICTURE_VIEW = { fx: 0, fy: 0.62, distance: 8.6 }

const CHAPTERS = [
  { id: 'remote', title: 'A remote for the Osmo Pocket\u00a03', text: 'Live picture, joystick and every shooting mode, in a 4\u00a0cm square.', start: { rx: 0.1, ry: 1.25, rz: 0 }, look: { ...WHOLE, distance: 15, names: 1 },
    *play() {
      yield go(hand, { rx: 0.34, ry: -0.42 }, 2.6)
      yield* name(['AI button', 'Touchscreen'], 1.5)
      yield go(hand, { ...UNDER, rx: -0.5 }, 1.5)
      yield* name(['Settings button', 'USB-C', 'Power'], 1.5)
      yield go(hand, { ...FLAT, ry: 0 }, 1.4)
      yield* name(['Live picture', 'Center', 'Turn around', 'Menu', 'Joystick', 'Shutter'], 2.2)
      yield go(hand, FRONT, 1.2)
    } },
  { id: 'ai-button', title: 'One button takes the photo', text: 'Press AI, from any screen.', start: FRONT, look: WHOLE,
    *play() {
      yield 0.3
      go(view, { fx: 0.2, fy: 0.95, distance: 11.2 }, 1.6)
      yield go(hand, OVER, 1.6)
      yield* point('ai')
      yield 0.25
      yield* pressAI()
      yield 1.9
      yield* pressAI()
      yield 1.9
      yield* hide()
    } },
  { id: 'switch', title: 'Hold it to switch modes', text: 'Photo to video and back. Then press once to record.', start: OVER, look: { fx: 0.1, fy: 0.6, distance: 12.5 },
    *play() {
      yield* point('ai')
      yield 0.3
      yield* pressAI(0.8)
      yield 1.3
      yield* pressAI()
      yield 2.8
      yield* pressAI()
      yield 0.8
      yield* pressAI(0.8)
      yield 1
      yield* hide()
    } },
  { id: 'aim', title: 'Steer the gimbal', text: 'Drag the joystick. Push further to turn faster.', pocket: SIDE, start: { ...FRONT, ry: 0.2 }, look: { fx: 1.7, fy: 0, distance: 14.5 }, mode: MODE.video, speed: 60,
    *play() {
      yield 0.5
      yield* drag([STICK, [322, 362, 0.5, 0.75], [240, 362, 0.4, 0.8], [158, 362, 0.5, 1.5], [240, 362, 0.4, 0.8], [240, 284, 0.4, 0.5], [240, 362, 0.4, 0.8], [318, 400, 0.5, 0.7], [240, 362, 0.4, 0]])
      yield* hide()
    } },
  { id: 'sensitivity', title: 'Your own sensitivity', text: 'Slow enough for small corrections, or fast enough for a whip pan.', start: FLAT, look: SCREEN, mode: MODE.video, speed: 10,
    *play() {
      yield 0.4
      caption(null, 'At 10%, a full push creeps.')
      yield* drag([STICK, [322, 362, 0.3, 1.5], [240, 362, 0.3]])
      yield 0.5
      go(lens, { yaw: 0, pitch: 0 }, 1.4)
      go(view, { fx: -0.2, fy: -0.5, distance: 12 }, 1.3)
      yield go(hand, UNDER, 1.3)
      yield* point('boot', 0.8)
      yield 0.15
      yield* pressBoot()
      go(view, { fx: 0, fy: 0.4, distance: 8.6 }, 1.4)
      yield go(hand, FLAT, 1.4)
      caption(null, 'Set it from 10% to 100% in Settings.')
      yield* drag([[46, 209], [438, 209, 1.8, 0.5]])
      go(view, SCREEN, 1.2)
      yield* tap(...BACK)
      caption(null, 'At 100%, the same push is a whip pan.')
      yield* drag([STICK, [322, 362, 0.3, 1.5], [240, 362, 0.3]])
      yield* hide()
    } },
  { id: 'center', title: 'Center it, or turn it around', text: 'One tap each, right beside the picture.', start: FLAT, look: SCREEN, mode: MODE.video, speed: 100,
    *play() {
      yield 0.3
      yield* drag([STICK, [300, 300, 0.3, 0.45], [240, 362, 0.3]])
      go(view, PICTURE_VIEW, 1.2)
      yield* tap(32, 212)
      yield 1.2
      yield* tap(448, 212)
      yield 1.9
      yield* tap(32, 212)
      yield 1.1
      yield* hide()
    } },
  { id: 'track', title: 'Tap to track', text: 'Tap the boat and the Pocket\u00a03 follows it.', start: FLAT, look: PICTURE_VIEW, mode: MODE.video, boat: [-4, 5],
    *play() {
      yield 0.5
      const at = world.boatOnPicture()
      yield* point([64 + at.x * 352, 44 + at.y * 198], 0.5)
      yield 0.3
      const now = world.boatOnPicture()
      arrow.to = [64 + now.x * 352, 44 + now.y * 198]
      yield* tap(64 + now.x * 352, 44 + now.y * 198, 0.1)
      yield* hide()
      yield 4.5
    } },
  { id: 'tilt', title: 'Or just tilt it', text: 'Hold a finger on the circle and the camera copies your hand.', start: FLAT, look: WHOLE, mode: MODE.video,
    *play() {
      remote.boot()
      yield 0.5
      yield* tap(240, 359)
      yield 0.4
      yield* tap(240, 351)
      yield 0.3
      yield* drag([STICK, [240, 363, 0.5, 0.2]], false)
      state.tilting = { rx: hand.rx, ry: hand.ry, rz: hand.rz }
      remote.tilting(true)
      go(hand, { sway: 0 }, 0.3)
      yield go(hand, { ry: -0.6, rz: -0.06 }, 1.3)
      yield go(hand, { ry: 0.5, rz: 0.06 }, 1.9)
      yield go(hand, { ry: 0, rx: 0.4, rz: 0 }, 1.3)
      yield go(hand, { rx: -0.25 }, 1.3)
      yield go(hand, FLAT, 1)
      state.tilting = null
      remote.tilting(false)
      remote.finger(240, 363, false)
      up()
      go(hand, { sway: 1 }, 1)
      yield* hide()
    } },
  { id: 'modes', title: 'Every mode, one tap away', text: 'Size, frame rate, color, zoom and exposure come along.', start: FLAT, look: SCREEN, mode: MODE.video,
    *play() {
      yield 0.3
      yield* tap(...MENU)
      const beat = function* (x, title, text, side) {
        go(view, { fx: side * 0.35, fy: 0.45, distance: 8.9 }, 1.3)
        go(hand, { rx: 0.06, ry: -side * 0.16 }, 1.5)
        if (x) yield* tap(x, 48)
        caption(title, text)
        yield 0.3
        if (x) yield* hide()
      }
      yield* beat(0, 'Video', 'Up to 4K, with zoom, exposure and color.', -1)
      yield 0.6
      yield* drag([[60, 130], [330, 130, 0.9, 0.2]])
      yield* beat(MODE_AT.photo, 'Photo', 'Shape, RAW, a timer, and the intervalometer.', -0.5)
      yield 1.9
      yield* beat(MODE_AT.slow, 'Slow motion', '4K at up to 120 frames a second.', 0)
      yield 1.2
      yield* beat(MODE_AT.timelapse, 'Timelapse', 'The camera takes the pictures and makes the video.', 0.5)
      yield 1.2
      yield* beat(MODE_AT.panorama, 'Panorama', 'A 180° sweep, or 3 by 3.', 1)
      yield 1.1
      go(view, SCREEN, 1.4)
      go(hand, FLAT, 1.4)
      yield* tap(...BACK)
      yield 0.3
      yield* tap(...SHUTTER)
      yield* hide()
      yield 4.2
    } },
  { id: 'intervalometer', title: 'The missing intervalometer', text: 'One photo every 10 seconds, or from 1 second to 5 minutes.', start: FRONT, look: WHOLE, mode: MODE.photo, boat: [20, -0.35], day: 0.1,
    *play() {
      yield 0.3
      go(hand, FLAT, 1.4)
      go(view, SCREEN, 1.4)
      yield* tap(...MENU)
      yield 0.5
      yield* tap(358, 353)
      go(view, { fx: 0, fy: 0.3, distance: 8.6 }, 1.6)
      go(hand, { rx: 0.14, ry: -0.12 }, 1.6)
      yield 1.2
      caption(null, 'Choose how often.')
      yield* tap(63, 230, 0.8)
      yield 1.1
      caption(null, 'Then how many, or no limit.')
      go(view, { fy: -0.35 }, 1)
      yield* tap(417, 334, 0.8)
      yield 0.4
      yield* hide()
      go(view, SCREEN, 1.3)
      go(hand, FLAT, 1.3)
      yield 2.6
      yield* tap(...BACK)
      yield* tap(...BACK, 0.2)
      yield* tap(...SHUTTER, 0.5)
      caption('50 photos, hands off', 'Sped up here. The remote takes each one and keeps count.')
      yield* hide()
      yield 1
      go(view, WHOLE, 9)
      go(hand, { ry: 0.2, rx: 0.08 }, 9)
      for (const [rate, seconds] of [[6, 2], [25, 1], [60, 1], [95, 0]]) { sky.rate = rate; remote.intervalSpeed(rate); yield seconds }
      while (state.taken < PHOTOS) yield 0.1
      sky.rate = 1
      yield 1.6
      // The run becomes the film it was taken for.
      state.frame = 0
      go(film, { shown: 1 }, 0.35)
      yield 0.35
      go(view, { shiftX: 0, shiftY: 0 }, 1.5)
      document.documentElement.classList.add('leaving')
      yield go(film, { out: 1 }, 1.5)
      document.documentElement.classList.replace('leaving', 'film')
      caption('And there is your timelapse', 'Made from the 50 photos, which you also keep.')
      for (; state.frame < PHOTOS - 1; state.frame++) yield 0.08
      yield 0.8
    } },
  { id: 'end', title: 'That\u2019s the remote', text: 'Open source, built on an ESP-Mosaico.', start: { rx: 0.05, ry: 0.9, rz: 0 }, look: WHOLE, mode: MODE.photo,
    *play() {
      yield go(hand, { rx: 0.4, ry: -0.42 }, 3.4)
      yield 2.5
    } },
]

// MARK: - Playing

const heading = document.querySelector('h1'), words = document.querySelector('#words'), captions = document.querySelector('#caption'), rail = document.querySelector('nav')
function caption(title, text) {
  if (title) heading.textContent = title
  words.textContent = text
  for (const e of title ? [heading, words] : [words]) e.animate([{ opacity: 0, transform: 'translateY(8px)' }, { opacity: 1, transform: 'none' }], { duration: 450, easing: 'cubic-bezier(.2,.7,.2,1)' })
}
const resting = () => {
  const portrait = stage.width < stage.height
  if (film.shown) return { shiftX: 0, shiftY: 0, words: state.clean ? 0 : 1 }
  return { shiftX: state.clean || portrait ? 0 : 0.15, shiftY: portrait && !state.clean ? 0.1 : 0, words: state.clean ? 0 : 1 }
}

async function enter(i, { glide = true } = {}) {
  const mine = ++generation, c = CHAPTERS[i], seconds = glide ? 1.3 : 0
  chapter = i
  script = []
  const fresh = await startRemote({ mode: c.mode ?? MODE.photo, speed: c.speed ?? 30, heard: (...said) => mine === generation && heard(...said) })
  if (mine !== generation) return
  remote = fresh
  tweens = new Map()
  lens.yaw = ((lens.yaw + 180) % 360 + 360) % 360 - 180
  Object.assign(push, { x: 0, y: 0, vx: 0, vy: 0 })
  Object.assign(arrow, { to: null, from: null, t: 1, press: 0, held: 0, ripple: 1 })
  Object.assign(state, { tracking: false, tilting: null, taken: 0, shots: [], frame: 0 })
  document.documentElement.classList.remove('leaving', 'film')
  for (const n of Object.values(names)) go(n, { shown: 0 }, 0.2)
  go(film, { shown: 0 }, 0.3)
  Object.assign(sky, { rate: 1 })
  ;[world.boatYaw, world.boatSpeed] = c.boat ?? [8, -0.25]
  go(arrow, { shown: 0 }, 0.2)
  go(keys, { ai: 0, boot: 0 }, 0.1)
  go(sky, { day: c.day ?? 0.18 }, seconds)
  go(lens, { yaw: 0, pitch: 0, zoom: 1, ev: 0 }, seconds)
  go(hand, { ...c.start, sway: 1 }, seconds)
  go(pocket, c.pocket ?? AWAY, seconds)
  go(view, { ...resting(), names: 0, ...c.look }, seconds)
  if (!glide) tick(0.02)
  ended = false
  caption(c.title, c.text)
  history.replaceState(null, '', `#${c.id}`)
  rail.querySelectorAll('button').forEach((b, k) => b.setAttribute('aria-current', k === i))
  remote.picture(picture())
  remote.advance(0.3)
  stage.screenChanged(remote.pixels)
  spawn(function* () {
    yield seconds + 0.2
    film.out = 0
    yield* c.play()
    yield 1.2
    ended = true
    if (touring) enter((chapter + 1) % CHAPTERS.length)
  }())
}

function picture() { aimWorld(); return stage.filmSmall() }

let pictureAt = 0
function tick(dt) {
  clock += dt
  runScripts(dt)
  for (const [what, names] of tweens) for (const [name, w] of Object.entries(names)) {
    w.t += dt
    const t = w.seconds ? Math.min(1, w.t / w.seconds) : 1
    what[name] = w.from + (w.to - w.from) * w.curve(t)
    if (t === 1) delete names[name]
  }
  // The gimbal: gently up to speed, and never past what the real one can tilt.
  push.vx += (push.x * TOP_TURN - push.vx) * Math.min(1, dt * 9)
  push.vy += (push.y * TOP_TURN * 0.6 - push.vy) * Math.min(1, dt * 9)
  if (Math.abs(push.vx) > 0.05) lens.yaw += push.vx * dt
  if (Math.abs(push.vy) > 0.05) lens.pitch = Math.max(-38, Math.min(42, lens.pitch + push.vy * dt))
  if (state.tilting) {
    lens.yaw += ((state.tilting.ry - hand.ry) * 62 - lens.yaw) * Math.min(1, dt * 7)
    lens.pitch += ((hand.rx - state.tilting.rx) * 55 - lens.pitch) * Math.min(1, dt * 7)
  }
  sky.time += dt * sky.rate
  world.boatYaw += world.boatSpeed * dt * Math.min(sky.rate, 8)
  world.set(sky.time, sky.day)
  if (state.tracking) {
    lens.yaw += (world.boatYaw - lens.yaw) * Math.min(1, dt * 2.6)
    aimWorld()
    const at = world.boatOnPicture()
    remote.tracked(at.x, at.y, 0.2, 0.44)
  }
  pictureAt -= dt
  if (pictureAt <= 0) { pictureAt += PICTURE_EVERY; if (pictureAt < 0) pictureAt = 0; remote.picture(picture()) }
  if (remote.advance(dt)) stage.screenChanged(remote.pixels)
}

const turned = new stage.THREE.Vector3(), euler = new stage.THREE.Euler()
function draw() {
  const { sway } = hand, portrait = stage.width < stage.height
  stage.remote.position.y = Math.sin(clock * 1.1) * 0.03 * sway
  stage.remote.rotation.set(hand.rx + Math.sin(clock * 0.83) * 0.012 * sway, hand.ry + Math.sin(clock * 0.61) * 0.025 * sway, hand.rz + Math.sin(clock * 0.47) * 0.006 * sway, 'YXZ')
  stage.pocket.position.set(pocket.x, -4.6, pocket.z)
  stage.pocket.rotation.y = pocket.ry
  stage.key.castShadow = stage.floor.visible = stage.pocket.visible = pocket.x < 19 && !portrait
  stage.gimbal(lens.yaw, lens.pitch)
  for (const k of ['ai', 'boot']) stage.press(k, keys[k])
  // With words beside it, or on a phone, the whole remote has to fit.
  turned.set(view.fx, view.fy, 0.7).applyEuler(euler.set(hand.rx, hand.ry, hand.rz, 'YXZ'))
  const room = portrait ? 0 : 1 - 0.75 * view.words, far = portrait ? 27 : view.distance + (Math.max(0, 14 - view.distance) + 4.5 * view.names) * view.words
  Object.assign(stage.frame, { shiftX: view.shiftX, shiftY: view.shiftY, x: turned.x * (portrait ? 0 : view.fx > 1 ? 1 : room), y: turned.y * room, distance: far })
  stage.aimCamera()
  if (arrow.to) {
    const b = place(arrow.to), a = arrow.from ? place(arrow.from) : b
    Object.assign(stage.pointer, { x: a.x + (b.x - a.x) * arrow.t, y: a.y + (b.y - a.y) * arrow.t })
  }
  Object.assign(stage.pointer, { shown: arrow.shown, press: arrow.press })
  stage.ripple.visible = arrow.shown > 0.01
  stage.ripple.material.uniforms.age.value = arrow.ripple
  stage.ripple.material.uniforms.held.value = arrow.held
  for (const [n, [from, to, side]] of Object.entries(NAMES)) stage.label(n, stage.project(...from), stage.project(...to), side, portrait ? 0 : names[n].shown)
  aimWorld()
  stage.filmLive()
  const shot = state.shots[state.frame]
  if (shot && film.shown) {
    const { boatYaw } = world
    world.boatYaw = shot.boat
    world.set(shot.time, shot.day)
    stage.filmWide(film.out, film.shown)
    world.boatYaw = boatYaw
    world.set(sky.time, sky.day)
  } else stage.filmWide(0, 0)
  stage.draw()
}

// MARK: - The page

CHAPTERS.forEach((c, i) => {
  const b = document.createElement('button')
  b.title = b.ariaLabel = c.title
  b.onclick = () => enter(i)
  rail.append(b)
})
const turn = by => enter(Math.max(0, Math.min(CHAPTERS.length - 1, chapter + by)))
function setClean(on) { state.clean = on; document.documentElement.classList.toggle('clean', on); go(view, resting(), 0.8) }
const themes = ['light', 'dark']
let theme = query.has('dark') ? 'dark' : 'light'
function setTheme(name) { theme = name; stage.theme(name) }
function setTouring(on) { touring = on; document.querySelector('#all').setAttribute('aria-pressed', on); if (on && ended) turn(chapter === CHAPTERS.length - 1 ? -chapter : 1) }
const actions = {
  ArrowRight: () => turn(1), ArrowDown: () => turn(1), PageDown: () => turn(1), ArrowLeft: () => turn(-1), ArrowUp: () => turn(-1), PageUp: () => turn(-1),
  r: () => enter(chapter), h: () => setClean(!state.clean), b: () => setTheme(themes[1 - themes.indexOf(theme)]), a: () => setTouring(!touring),
  f: () => document.fullscreenElement ? document.exitFullscreen() : document.documentElement.requestFullscreen(), ' ': () => { paused = !paused },
}
addEventListener('keydown', e => {
  if (e.metaKey || e.ctrlKey || e.altKey) return
  const act = actions[e.key] ?? actions[e.key.toLowerCase()]
  if (act) { e.preventDefault(); act() }
})
document.querySelectorAll('[data-key]').forEach(b => { b.onclick = () => { actions[b.dataset.key](); b.blur() } })
let wheeled = 0
addEventListener('wheel', e => {
  e.preventDefault()
  const now = performance.now()
  if (Math.abs(e.deltaY) < 12 || now - wheeled < 1100) return
  wheeled = now
  turn(Math.sign(e.deltaY))
}, { passive: false })

// The screen is the real thing: a finger or mouse on it takes over from the tour.
const canvas = stage.renderer.domElement
let holding = null, swipe = null
function takeOver() {
  if (script.length) {
    remote.finger(...finger, false)
    remote.ai(false)
    remote.intervalSpeed(1)
    go(lens, { yaw: 0, pitch: 0 }, 0.8)
    go(keys, { ai: 0, boot: 0 }, 0.1)
    for (const n of Object.values(names)) go(n, { shown: 0 }, 0.2)
  }
  script = []
  ended = true
  setTouring(false)
  if (state.tilting) { state.tilting = null; remote.tilting(false) }
  sky.rate = 1
  go(hand, { sway: 1 }, 0.5)
  go(film, { shown: 0 }, 0.2)
  document.documentElement.classList.remove('leaving', 'film')
  go(arrow, { shown: 0, press: 0 }, 0.15)
  arrow.held = 0
}
canvas.addEventListener('pointerdown', e => {
  const hit = stage.pick(e.clientX, e.clientY)
  if (!hit || !['screen', 'ai', 'boot'].includes(hit.part)) { swipe = { x: e.clientX, y: e.clientY }; return }
  takeOver()
  canvas.setPointerCapture(e.pointerId)
  holding = hit
  if (hit.part === 'screen') remote.finger(hit.x, hit.y, true)
  else { go(keys, { [hit.part]: 1 }, 0.07, settle); if (hit.part === 'ai') remote.ai(true); else remote.boot() }
})
canvas.addEventListener('pointermove', e => {
  const hit = stage.pick(e.clientX, e.clientY)
  canvas.style.cursor = hit && ['screen', 'ai', 'boot'].includes(hit.part) ? 'pointer' : ''
  if (holding?.part === 'screen' && hit?.part === 'screen') { holding = hit; remote.finger(hit.x, hit.y, true) }
})
const release = e => {
  if (holding?.part === 'screen') remote.finger(holding.x, holding.y, false)
  else if (holding) { go(keys, { [holding.part]: 0 }, 0.2, settle); remote.ai(false) }
  else if (swipe) {
    const dx = e.clientX - swipe.x, dy = e.clientY - swipe.y
    if (Math.max(Math.abs(dx), Math.abs(dy)) > 50) turn(-Math.sign(Math.abs(dx) > Math.abs(dy) ? dx : dy))
  }
  holding = swipe = null
}
canvas.addEventListener('pointerup', release)
canvas.addEventListener('pointercancel', release)

const fit = () => { stage.resize(innerWidth, innerHeight, query.has('ratio') ? +query.get('ratio') : Math.min(devicePixelRatio, 2)); go(view, resting(), 0) }
addEventListener('resize', fit)
setTheme(theme)
document.documentElement.classList.toggle('clean', state.clean)
fit()
await enter(Math.max(0, CHAPTERS.findIndex(c => `#${c.id}` === location.hash)), { glide: false })
document.documentElement.classList.add('ready')

// `render.py` steps through time itself, so that every frame of a clip is there.
window.tour = { chapters: CHAPTERS.map(c => c.id), enter: id => enter(CHAPTERS.findIndex(c => c.id === id), { glide: false }), step() { tick(STEP); draw(); return ended } }
if (!query.has('still')) {
  let last = performance.now(), owed = 0
  stage.renderer.setAnimationLoop(now => {
    owed = Math.min(owed + (now - last) / 1000, 0.1)
    last = now
    if (paused) owed = 0
    for (; owed >= STEP; owed -= STEP) tick(STEP)
    draw()
  })
}
