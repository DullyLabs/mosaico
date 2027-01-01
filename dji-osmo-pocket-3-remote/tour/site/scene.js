// The stage: both devices, the light, the arrow, the names and the film. Distances are centimetres.
import * as THREE from 'three'
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js'
import { PICTURE } from './remote.js'
import { makeWorld } from './world.js'

const THEMES = {
  light: { top: '#f1eeea', bottom: '#d3cec8', floor: '#dedad5', shadow: 0.3, key: 2.6, rim: 5, fill: 1, case: '#1b1b1d', grip: '#232326' },
  dark: { top: '#2c2c30', bottom: '#101012', floor: '#151517', shadow: 0.55, key: 2.4, rim: 9, fill: 1.1, case: '#1b1b1d', grip: '#303034' },
}
function pinLabels(rows) {
  const c = document.createElement('canvas'), W = 1280, H = 170, g = c.getContext('2d')
  c.width = W; c.height = H
  g.fillStyle = '#0a0a0a'; g.fillRect(0, 0, W, H)
  g.textAlign = 'center'; g.textBaseline = 'middle'
  const cell = W / 10
  rows.forEach((row, j) => {
    let x = 0
    for (const [name, span = 1, kind] of row) {
      const w = cell * span
      g.fillStyle = kind === 'hot' ? '#f0501e' : kind === 'dark' ? '#3a3a3c' : kind === 'black' ? '#0a0a0a' : '#c9c8c5'
      g.fillRect(x + 3, j * H / 2 + 3, w - 6, H / 2 - 6)
      g.fillStyle = kind ? '#fff' : '#111'
      g.font = `600 ${name.length > 2 ? 46 : 54}px "Instrument Sans", sans-serif`
      g.fillText(name, x + w / 2, j * H / 4 * 2 + H / 4 + 3)
      x += w
    }
  })
  const t = new THREE.CanvasTexture(c)
  t.colorSpace = THREE.SRGBColorSpace
  t.anisotropy = 16
  return t
}
const POWER_PINS = [[['IN', 1, 'dark'], ['3V', 1, 'hot']], [['5V', 1, 'hot'], ['GND', 1, 'black']]]
const LEFT_PINS = [[['55'], ['19'], ['18'], ['17'], ['16'], ['15'], ['USJ', 2], ...POWER_PINS[0]], [['53'], ['48'], ['13'], ['12'], ['14'], ['4'], ['1'], ['0'], ...POWER_PINS[1]]]
const RIGHT_PINS = [[['CODEC', 5], ['38'], ['UART', 2], ...POWER_PINS[0]], [['46'], ['47'], ['11'], ['10'], ['39'], ['5'], ['1'], ['0'], ...POWER_PINS[1]]]

// Softboxes to reflect in the black case; what the case mirrors is most of its look.
function surroundings(renderer, dark) {
  const room = new THREE.Scene()
  const panel = (w, h, strength, x, y, z) => {
    const m = new THREE.Mesh(new THREE.PlaneGeometry(w, h), new THREE.MeshBasicMaterial({ color: new THREE.Color().setScalar(strength), side: THREE.DoubleSide }))
    m.position.set(x, y, z)
    m.lookAt(0, 0, 0)
    room.add(m)
  }
  room.background = new THREE.Color().setScalar(dark ? 0.012 : 0.16)
  panel(9, 5, dark ? 6 : 5, 0, 9, 3)
  panel(2.2, 9, dark ? 8 : 6, -9, 2, 2)
  panel(1.6, 9, dark ? 6 : 5, 9, 1, -1)
  panel(7, 2, dark ? 1.4 : 2, 2, -8, 5)
  panel(5, 1, dark ? 1.2 : 1, 3, 6, 10)
  const pmrem = new THREE.PMREMGenerator(renderer), map = pmrem.fromScene(room, 0.025).texture
  pmrem.dispose()
  return map
}

function arrowTexture() {
  const c = document.createElement('canvas')
  c.width = c.height = 256
  const g = c.getContext('2d')
  g.shadowColor = 'rgba(0,0,0,.35)'; g.shadowBlur = 16; g.shadowOffsetY = 8
  g.beginPath()
  for (const [x, y] of [[40, 24], [40, 196], [82, 158], [110, 222], [142, 208], [114, 146], [170, 146]]) g.lineTo(x, y)
  g.closePath()
  g.lineJoin = 'round'; g.lineWidth = 22; g.strokeStyle = '#fff'; g.stroke()
  g.shadowColor = 'transparent'; g.lineWidth = 4; g.strokeStyle = g.fillStyle = '#111'; g.fill(); g.stroke()
  const t = new THREE.CanvasTexture(c)
  t.colorSpace = THREE.SRGBColorSpace
  return t
}

export async function makeStage(canvas) {
  const renderer = new THREE.WebGLRenderer({ canvas, antialias: true, powerPreference: 'high-performance', preserveDrawingBuffer: true })
  renderer.toneMapping = THREE.NeutralToneMapping
  renderer.shadowMap.enabled = true
  renderer.shadowMap.type = THREE.VSMShadowMap
  renderer.autoClear = false
  const scene = new THREE.Scene()
  const camera = new THREE.PerspectiveCamera(24, 1, 1, 400)

  const colors = { top: { value: new THREE.Color() }, bottom: { value: new THREE.Color() } }
  const backdrop = new THREE.Mesh(new THREE.PlaneGeometry(2, 2), new THREE.ShaderMaterial({
    uniforms: colors, depthTest: false, depthWrite: false,
    vertexShader: 'varying vec2 p; void main(){ p = position.xy; gl_Position = vec4(position.xy, 1., 1.); }',
    fragmentShader: `varying vec2 p; uniform vec3 top, bottom;
      void main(){ float d = length((p - vec2(.25, .25)) * vec2(.75, .85)); vec3 c = mix(top, bottom, smoothstep(.0, 1.5, d));
      c += (fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453) - .5) / 255.; gl_FragColor = vec4(c, 1.); }`,
  }))
  backdrop.frustumCulled = false
  backdrop.renderOrder = -10
  scene.add(backdrop)

  const key = new THREE.DirectionalLight('#fff6ec', 2.6)
  key.position.set(-14, 40, 16)
  key.target.position.set(4, 0, -7)
  key.castShadow = true
  key.shadow.mapSize.set(2048, 2048)
  Object.assign(key.shadow.camera, { left: -34, right: 34, top: 34, bottom: -34, near: 1, far: 110 })
  key.shadow.radius = 9
  key.shadow.blurSamples = 20
  key.shadow.bias = -0.0006
  scene.add(key, key.target)
  // From behind, so that black stands out from black.
  const rims = [[-22, 12, -52], [30, 16, -50]].map(at => {
    const l = new THREE.DirectionalLight('#dfe8ff', 1)
    l.position.set(...at)
    l.target.position.set(4, 0, -14)
    scene.add(l, l.target)
    return l
  })
  const floor = new THREE.Mesh(new THREE.CircleGeometry(9, 48), new THREE.ShadowMaterial({ opacity: 0.3 }))
  floor.rotation.x = -Math.PI / 2
  floor.position.set(7.5, -4.6, -14)
  floor.receiveShadow = true
  scene.add(floor)

  // What the camera sees goes to its own screen, to the remote, and onto each photo.
  const world = makeWorld()
  const live = new THREE.WebGLRenderTarget(704, 396, { colorSpace: THREE.SRGBColorSpace, samples: 4, generateMipmaps: true, minFilter: THREE.LinearMipmapLinearFilter })
  const small = new THREE.WebGLRenderTarget(PICTURE.w, PICTURE.h, { colorSpace: THREE.SRGBColorSpace, samples: 4 })
  const wide = new THREE.WebGLRenderTarget(16, 9, { colorSpace: THREE.SRGBColorSpace, samples: 4, generateMipmaps: true, minFilter: THREE.LinearMipmapLinearFilter })
  const bytes = new Uint8Array(PICTURE.w * PICTURE.h * 4)

  const screenData = new Uint8Array(480 * 480 * 4)
  const screen = new THREE.DataTexture(screenData, 480, 480)
  Object.assign(screen, { colorSpace: THREE.SRGBColorSpace, flipY: true, generateMipmaps: true, minFilter: THREE.LinearMipmapLinearFilter, magFilter: THREE.LinearFilter, anisotropy: 16 })

  const M = (color, roughness, metalness = 0, more = {}) => new THREE.MeshPhysicalMaterial({ color, roughness, metalness, ...more })
  const corners = m => { // the real panel has round corners
    m.onBeforeCompile = s => {
      s.fragmentShader = s.fragmentShader.replace('#include <emissivemap_fragment>', `#include <emissivemap_fragment>
        vec2 q = max(abs(vEmissiveMapUv - .5) - (.5 - .117), 0.); if (length(q) > .117) discard;`)
    }
    return m
  }
  const glowing = (map, strength = 1) => M('#000', 0.12, 0, { emissive: '#fff', emissiveMap: map, emissiveIntensity: strength, envMapIntensity: 0.06 })
  const materials = {
    case: M('#131314', 0.34, 0.6, { envMapIntensity: 2.4 }),
    hole: M('#020202', 0.9), plate: M('#0c0c0d', 0.5), gold: M('#d9a441', 0.3, 1), steel: M('#8d8f94', 0.3, 1), steel_dark: M('#55575c', 0.3, 1),
    glass: M('#020203', 0.07, 0, { clearcoat: 1, clearcoatRoughness: 0.03, envMapIntensity: 0.16 }),
    orange: M('#c93000', 0.62, 0, { envMapIntensity: 0.6 }),
    screen: corners(glowing(screen)), pocket_screen: glowing(live.texture, 0.95),
    pins_left: M('#fff', 0.55, 0, { map: pinLabels(LEFT_PINS) }), pins_right: M('#fff', 0.55, 0, { map: pinLabels(RIGHT_PINS) }),
    grip: M('#232326', 0.62, 0.1), grip_dark: M('#141416', 0.7), rubber: M('#0f0f10', 0.85), head: M('#151517', 0.45, 0.35), head_dark: M('#0c0c0d', 0.6, 0.2),
    record: M('#f08a24', 0.4), led: M('#000', 0.5, 0, { emissive: '#35ff6a', emissiveIntensity: 2 }),
    ring: M('#3c3d41', 0.35, 0.9), lens_window: M('#04070a', 0.05, 0, { clearcoat: 1, iridescence: 0.6, iridescenceIOR: 1.6, envMapIntensity: 0.8 }),
    lens: M('#0a1f1c', 0.03, 0.2, { clearcoat: 1, iridescence: 1, iridescenceIOR: 1.9, envMapIntensity: 1.6 }),
  }
  const { scene: models } = await new GLTFLoader().loadAsync('./models.glb')
  const parts = {}
  models.traverse(o => {
    parts[o.name] ??= o
    if (!o.isMesh) return
    const material = materials[o.material.name]
    if (!material) throw Error(`no material ${o.material.name}`)
    if (material.map || material.emissiveMap) { // glTF counts a texture's rows from the top, three.js from the bottom
      const { uv } = o.geometry.attributes
      for (let i = 0; i < uv.count; i++) uv.setY(i, 1 - uv.getY(i))
    }
    o.material = material
    o.castShadow = o.receiveShadow = !['screen', 'pocket_screen', 'glass'].includes(o.material.name)
  })
  // `hand` is moved about, and the unit inside it sways.
  const remote = new THREE.Group(), pocket = new THREE.Group()
  remote.add(parts.mosaico)
  pocket.add(parts.pocket3)
  pocket.scale.setScalar(0.46)
  scene.add(remote, pocket)
  const rest = Object.fromEntries(['ai', 'boot', 'power'].map(k => [k, parts[k].position.y]))

  // The timelapse, which leaves the remote's screen to fill the page.
  const film = new THREE.Mesh(new THREE.PlaneGeometry(1, 0.5625), new THREE.MeshBasicMaterial({ map: wide.texture, toneMapped: false, depthTest: false, transparent: true }))
  film.renderOrder = 5
  film.visible = false
  scene.add(film)

  const paper = new THREE.PlaneGeometry(1, 1)
  const overlay = new THREE.Scene(), flat = new THREE.OrthographicCamera(0, 1, 1, 0, -1, 1)
  const arrow = new THREE.Mesh(paper, new THREE.MeshBasicMaterial({ map: arrowTexture(), transparent: true, depthTest: false, toneMapped: false }))
  const ripple = new THREE.Mesh(paper, new THREE.ShaderMaterial({
    transparent: true, depthTest: false, uniforms: { age: { value: 1 }, held: { value: 0 } },
    vertexShader: 'varying vec2 p; void main(){ p = uv * 2. - 1.; gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.); }',
    fragmentShader: `varying vec2 p; uniform float age, held;
      float ring(float r, float w){ float d = abs(length(p) - r), e = fwidth(d); return 1. - smoothstep(w - e, w + e, d); }
      void main(){ float a = ring(mix(.15, .9, 1. - pow(1. - age, 3.)), .055 * (1. - age) + .01) * (1. - age);
        float turn = fract(atan(p.x, p.y) / 6.28318530718 + 1.); float h = ring(.62, .06);
        vec3 c = vec3(1., .33, .08); float o = max(a, h * (held > 0. ? (turn < held ? 1. : .22) : 0.));
        gl_FragColor = vec4(c, o); #include <colorspace_fragment>
      }`.replace('; #include', ';\n #include'),
  }))
  overlay.add(ripple, arrow)
  arrow.renderOrder = 2

  // A name beside a part, joined to it by a thin line.
  const labels = new Map()
  function makeLabel(words) {
    const c = document.createElement('canvas'), g = c.getContext('2d')
    c.width = 1024; c.height = 128
    g.font = '500 84px "Instrument Sans", sans-serif'
    g.fillStyle = '#fff'
    g.textBaseline = 'middle'
    g.fillText(words, 4, 68)
    const t = new THREE.CanvasTexture(c)
    t.generateMipmaps = true
    t.minFilter = THREE.LinearMipmapLinearFilter
    const mark = () => new THREE.MeshBasicMaterial({ transparent: true, depthTest: false, toneMapped: false })
    const text = new THREE.Mesh(new THREE.PlaneGeometry(1, 1), mark()), line = new THREE.Mesh(new THREE.PlaneGeometry(1, 1), mark()), dot = new THREE.Mesh(new THREE.CircleGeometry(0.5, 24), mark())
    text.material.map = t
    overlay.add(line, dot, text)
    return { text, line, dot, width: g.measureText(words).width + 8 }
  }

  const stage = {
    floor, key,
    // `from` is on the part and `to` where the words go, both on the page. `side` is the end of the words the line meets: 1 left, -1 right, 0 the middle.
    label(words, from, to, side, shown) {
      if (!labels.has(words)) labels.set(words, makeLabel(words))
      const { text, line, dot, width } = labels.get(words), u = Math.min(stage.width, stage.height * 1.78) / 1920
      const size = Math.max(15, 42 * u), h = size * 128 / 84, w = h * 8, long = width / 1024 * w, flip = y => stage.height - y
      for (const m of [text, line, dot]) { m.visible = shown > 0.01; m.material.opacity = shown; m.material.color.set('#f2490f') }
      text.material.color.set(document.documentElement.dataset.theme === 'dark' ? '#f4f2ef' : '#161617')
      text.scale.set(w, h, 1)
      text.position.set(to.x + w / 2 - (side === 1 ? 0 : side === -1 ? long : long / 2), flip(to.y), 0)
      const gap = side ? { x: -side * 12 * u, y: 0 } : { x: 0, y: (to.y < from.y ? 1 : -1) * size * 0.75 }
      const end = { x: to.x + gap.x, y: to.y + gap.y }, dx = (end.x - from.x) * shown, dy = (end.y - from.y) * shown
      line.scale.set(Math.hypot(dx, dy), Math.max(1, 2.4 * u), 1)
      line.rotation.z = Math.atan2(-dy, dx)
      line.position.set(from.x + dx / 2, flip(from.y + dy / 2), 0)
      dot.scale.setScalar(Math.max(5, 11 * u))
      dot.position.set(from.x, flip(from.y), 0)
    },
    THREE, renderer, scene, camera, world, parts, remote, pocket, arrow, ripple, materials,
    pointer: { x: 0, y: 0, shown: 0, press: 0 },
    frame: { shiftX: 0, shiftY: 0, distance: 14, x: 0, y: 0 },
    width: 1, height: 1,
    theme(name) {
      const t = THEMES[name]
      colors.top.value.set(t.top).convertLinearToSRGB()
      colors.bottom.value.set(t.bottom).convertLinearToSRGB()
      scene.environment?.dispose()
      scene.environment = surroundings(renderer, name === 'dark')
      for (const m of Object.values(materials)) { m.userData.shine ??= m.envMapIntensity; m.envMap = scene.environment; m.envMapIntensity = m.userData.shine * t.fill }
      key.intensity = t.key
      for (const l of rims) l.intensity = t.rim
      for (const n of ['grip', 'head']) materials[n].color.set(t.grip)
      floor.material.opacity = t.shadow
      materials.case.color.set(t.case)
      document.documentElement.dataset.theme = name
    },
    resize(w, h, ratio) {
      wide.setSize(Math.min(3840, Math.ceil(Math.max(w, h * 16 / 9) * ratio)), Math.min(2160, Math.ceil(Math.max(h, w * 9 / 16) * ratio)))
      renderer.setPixelRatio(ratio)
      renderer.setSize(w, h, false)
      stage.width = w
      stage.height = h
      camera.aspect = w / h
      flat.right = w
      flat.top = h
      flat.updateProjectionMatrix()
    },
    screenChanged(pixels) { screenData.set(pixels); screen.needsUpdate = true },
    press(name, amount) { parts[name].position.y = rest[name] + (name === 'ai' ? -1 : 1) * amount * 0.075 },
    gimbal(yaw, pitch) {
      parts.pan.rotation.y = -yaw * Math.PI / 180
      parts.tilt.rotation.x = -pitch * Math.PI / 180
    },
    film(target) {
      renderer.setRenderTarget(target)
      renderer.clear()
      renderer.render(world.scene, world.camera)
      renderer.setRenderTarget(null)
    },
    filmLive() { stage.film(live) },
    // The picture as the remote gets it: bytes, bottom row first.
    filmSmall() { stage.film(small); renderer.readRenderTargetPixels(small, 0, 0, PICTURE.w, PICTURE.h, bytes); return bytes },
    // `out` is how far the film has left the screen: 0 lies on the remote's picture, 1 fills the page.
    filmWide(out, shown) {
      film.visible = shown > 0.01
      if (!film.visible) return
      stage.film(wide)
      film.material.opacity = shown
      const at = parts.mosaico.localToWorld(new THREE.Vector3(0, 0.776, 0.72)), turned = parts.mosaico.getWorldQuaternion(new THREE.Quaternion())
      const near = 5, h = 2 * near * Math.tan(camera.fov * Math.PI / 360), full = Math.max(h * camera.aspect, h * 16 / 9)
      film.position.lerpVectors(at, new THREE.Vector3(camera.position.x, camera.position.y, camera.position.z - near), out)
      film.quaternion.slerpQuaternions(turned, new THREE.Quaternion(), out)
      film.scale.setScalar(2.845 + (full - 2.845) * out)
    },
    // A point on the page for one on the remote, in the remote's own centimetres.
    project(x, y, z) {
      const p = parts.mosaico.localToWorld(new THREE.Vector3(x, y, z)).project(camera)
      return { x: (p.x / 2 + 0.5) * stage.width, y: (0.5 - p.y / 2) * stage.height }
    },
    // The screen's pixel under a point on the page, or nothing.
    pick(x, y) {
      const ray = new THREE.Raycaster()
      ray.setFromCamera(new THREE.Vector2(x / stage.width * 2 - 1, 1 - y / stage.height * 2), camera)
      const hit = ray.intersectObjects([parts.screen, parts.body, parts.ai, parts.boot], true)[0]
      if (!hit) return null
      return hit.object === parts.screen ? { part: 'screen', x: hit.uv.x * 480, y: (1 - hit.uv.y) * 480 } : { part: hit.object.name }
    },
    aimCamera() {
      const f = stage.frame, { width: w, height: h } = stage
      camera.position.set(f.x, f.y, f.distance)
      camera.setViewOffset(w, h, -f.shiftX * w, f.shiftY * h, w, h)
      camera.updateMatrixWorld()
      scene.updateMatrixWorld()
    },
    draw() {
      renderer.clear()
      renderer.render(scene, camera)
      const { x, y, shown, press } = stage.pointer, size = Math.max(44, Math.min(stage.width, stage.height * 1.5) * 0.052)
      arrow.visible = shown > 0.01
      arrow.material.opacity = shown
      const s = size * (1 - press * 0.16)
      arrow.scale.set(s, s, 1)
      arrow.position.set(x + s * (0.5 - 40 / 256), stage.height - y - s * (0.5 - 24 / 256), 0)
      ripple.scale.set(size * 1.9, size * 1.9, 1)
      ripple.position.set(x, stage.height - y, 0)
      renderer.clearDepth()
      renderer.render(overlay, flat)
    },
  }
  return stage
}
