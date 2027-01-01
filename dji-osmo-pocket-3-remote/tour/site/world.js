// What the pretend Pocket 3 films: a bay ringed by mountains, from afternoon to night. All in one shader style, in linear colour.
import * as THREE from 'three'

const C = hex => new THREE.Color(hex)
const TIMES = [ // afternoon, golden hour, sunset, dusk, night
  { at: 0, sky: '#2a78c4', low: '#bcd9e4', sun: '#fff3d6', land: '#4c7a50', sea: '#1f7396', up: 0.42, glow: 0.35 },
  { at: 0.35, sky: '#4f88b8', low: '#ffd9a0', sun: '#ffdf9e', land: '#6b7350', sea: '#3f7f92', up: 0.24, glow: 0.8 },
  { at: 0.6, sky: '#4a5f98', low: '#ff9a5c', sun: '#ff9a4a', land: '#4f4a52', sea: '#5a6a8a', up: 0.085, glow: 1 },
  { at: 0.8, sky: '#232d5c', low: '#c8607a', sun: '#ff6a4a', land: '#2b2c46', sea: '#3a3f6c', up: -0.03, glow: 0.7 },
  { at: 1, sky: '#0b1230', low: '#2c3a68', sun: '#40508a', land: '#10152c', sea: '#141d40', up: -0.16, glow: 0.15 },
].map(t => ({ ...t, sky: C(t.sky), low: C(t.low), sun: C(t.sun), land: C(t.land), sea: C(t.sea) }))

const uniforms = {
  sky: { value: C(0) }, low: { value: C(0) }, sun: { value: C(0) }, land: { value: C(0) }, sea: { value: C(0) },
  sunAt: { value: new THREE.Vector3() }, glow: { value: 0 }, night: { value: 0 }, time: { value: 0 }, exposure: { value: 1 },
}
const NOISE = `
float hash(vec2 p){ p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }
float noise(vec2 p){ vec2 i = floor(p), f = fract(p); f = f * f * (3. - 2. * f);
  return mix(mix(hash(i), hash(i + vec2(1,0)), f.x), mix(hash(i + vec2(0,1)), hash(i + vec2(1,1)), f.x), f.y); }
float fbm(vec2 p){ float s = 0., a = .5; for (int i = 0; i < 5; i++) { s += a * noise(p); p = p * 2.03 + 7.1; a *= .5; } return s; }
uniform vec3 sky, low, sun, land, sea, sunAt; uniform float glow, night, time, exposure;
vec3 air(vec3 d){
  float up = max(d.y, 0.), near = max(dot(d, sunAt), 0.);
  vec3 c = mix(low, sky, pow(smoothstep(0., .55, up), .62));
  c += sun * (pow(near, 6.) * .16 + pow(near, 40.) * .3) * glow;
  return c; }
`
const shader = (vertex, fragment, more = {}, options = {}) => new THREE.ShaderMaterial({
  uniforms: { ...uniforms, ...more },
  vertexShader: `varying vec3 at; varying vec3 n; varying vec2 vUv; void main(){ vec4 w = modelMatrix * vec4(position, 1.); at = w.xyz; n = normalize(mat3(modelMatrix) * normal); vUv = uv; ${vertex} gl_Position = projectionMatrix * viewMatrix * w; }`,
  fragmentShader: `varying vec3 at; varying vec3 n; varying vec2 vUv; uniform vec3 own; uniform float lamp; ${NOISE} void main(){ vec3 c; ${fragment} gl_FragColor = vec4(c * exposure, 1.); }`,
  ...options,
})

export function makeWorld() {
  const scene = new THREE.Scene()
  const camera = new THREE.PerspectiveCamera(46, 352 / 198, 0.1, 900)
  camera.position.set(0, 7, 0)
  camera.rotation.order = 'YXZ'

  scene.add(new THREE.Mesh(new THREE.SphereGeometry(800, 48, 32), shader('', `
    vec3 d = normalize(at - vec3(0., 7., 0.));
    c = air(d);
    float disc = smoothstep(.99925, .99955, dot(d, sunAt));
    c = mix(c, sun * 1.5, disc * smoothstep(-.06, .0, sunAt.y));
    vec2 p = d.xz / max(d.y + .12, .05);
    float cloud = smoothstep(.5, .86, fbm(p * .8 + vec2(time * .012, 0.))) * smoothstep(.02, .2, d.y) * .8;
    vec3 lit = mix(low * 1.05, sun, .45 + .4 * pow(max(dot(d, sunAt), 0.), 3.));
    c = mix(c, lit, cloud * (1. - night * .85));
    vec2 s = floor(d.xz / (d.y + .35) * 150.);
    float star = step(.9965, hash(s)) * smoothstep(.06, .3, d.y) * (1. - cloud);
    c += star * night * vec3(.8, .88, 1.) * (.4 + .6 * hash(s + 3.));`, {}, { side: THREE.BackSide, depthWrite: false })))

  const seaMesh = new THREE.Mesh(new THREE.CircleGeometry(700, 64), shader('', `
    vec3 v = normalize(at - cameraPosition); float far = length(at.xz - cameraPosition.xz);
    vec2 q = at.xz * vec2(.22, .22); float still = exp(-far * .006);
    float a = noise(q + time * .35) + noise(q * 2.3 - time * .5) * .5, b = noise(q.yx + 9. - time * .3) + noise(q.yx * 2.1 + time * .45) * .5;
    vec3 m = normalize(vec3((a - .75) * .22 * still + (a - .75) * .03, 1., (b - .75) * .22 * still + (b - .75) * .03));
    vec3 r = reflect(v, m); r.y = abs(r.y);
    float fres = .12 + .88 * pow(1. - max(dot(-v, m), 0.), 4.);
    c = mix(sea * .75, air(r), clamp(fres, 0., 1.));
    vec3 flat_ = normalize(vec3(r.x, r.y * .35 , r.z)), s2 = normalize(vec3(sunAt.x, max(sunAt.y, .0) * .35, sunAt.z));
    c += sun * pow(max(dot(flat_, s2), 0.), 220.) * 1.1 * step(-.05, sunAt.y) * glow;
    c = mix(c, air(vec3(v.x, .0, v.z)), smoothstep(150., 620., far) * .75);`))
  seaMesh.rotation.x = -Math.PI / 2
  scene.add(seaMesh)

  // Ranges one behind another, each paler with the air in front of it.
  const ridge = (radius, height, rough, seed, haze, floor = 0.15) => {
    const N = 720, verts = [], index = [], uv = []
    const wave = a => {
      let h = 0
      for (let k = 1, amp = 1; k < 9; k++, amp *= 0.55) h += amp * Math.sin(a * Math.round(k * rough + seed * 0.7) + seed * k * 1.7)
      return h
    }
    for (let i = 0; i <= N; i++) {
      const a = i / N * Math.PI * 2, jag = (Math.abs(Math.sin(a * 97 + seed)) + Math.abs(Math.sin(a * 211 + seed * 2)) * 0.5) * (height > 60 ? 0.012 : 0.05)
      const h = height * Math.max(floor, 0.5 + 0.28 * wave(a) + jag)
      for (let j = 0; j <= 6; j++) {
        const t = j / 6, r = radius - (1 - t) * height * 0.9
        verts.push(Math.sin(a) * r, h * t - 0.5, -Math.cos(a) * r)
        uv.push(i / N, t)
        if (i && j) { const p = i * 7 + j; index.push(p - 8, p - 1, p, p - 8, p, p - 7) }
      }
    }
    const g = new THREE.BufferGeometry()
    g.setAttribute('position', new THREE.Float32BufferAttribute(verts, 3))
    g.setAttribute('uv', new THREE.Float32BufferAttribute(uv, 2))
    g.setIndex(index)
    g.computeVertexNormals()
    scene.add(new THREE.Mesh(g, shader('', `
      vec3 d = normalize(at - cameraPosition);
      float grain = fbm(vec2(vUv.x * ${(radius * 1.2).toFixed(1)}, vUv.y * 5.)), lit = .5 + .5 * dot(normalize(n * (gl_FrontFacing ? 1. : -1.)), sunAt);
      c = land * (.35 + .8 * grain) * (.55 + .6 * lit) + sun * land * pow(lit, 3.) * glow * .9;
      float snow = smoothstep(.62, .8, vUv.y + (grain - .5) * .7) * ${height > 60 ? '.75' : '0.'};
      c = mix(c, mix(low, vec3(1.), .35) * (.4 + .6 * lit) * (1. - night * .8), snow);
      c = mix(c, air(vec3(d.x, .03, d.z)), ${haze.toFixed(2)} + .18 * (1. - vUv.y));`, {}, { side: THREE.DoubleSide })))
  }
  ridge(560, 150, 3, 2.3, 0.4)
  ridge(430, 78, 4, 5.1, 0.24)
  ridge(300, 30, 5, 8.4, 0.08, 0.02)

  const paint = (hex, lamp = 0) => shader('', `
    float lit = .5 + .5 * dot(normalize(n), sunAt);
    c = own * mix(low, sun, .5) * (.25 + 1. * lit) * (1. - night * .8);
    c = mix(c, air(normalize(vec3(at.x, 1., at.z))), clamp(length(at.xz) / 900., 0., .5));
    c = mix(c, own * 1.6, lamp * smoothstep(.1, .7, night));`, { own: { value: C(hex) }, lamp: { value: lamp } }, { side: THREE.DoubleSide })
  const add = (parent, geometry, material, x = 0, y = 0, z = 0) => {
    const m = new THREE.Mesh(geometry, material)
    m.position.set(x, y, z)
    parent.add(m)
    return m
  }
  const white = paint('#fbf4e8'), red = paint('#d8402c'), rock = paint('#5c5348'), window_ = paint('#ffd27a', 1)

  // A lighthouse on its rock, left of the middle.
  const light = new THREE.Group()
  for (let i = 0; i < 9; i++) {
    const r = add(light, new THREE.DodecahedronGeometry(5 + (i * 7 % 5), 0), rock, Math.cos(i * 2.4) * i * 2.6, -1.5, Math.sin(i * 2.4) * i * 1.6)
    r.rotation.set(i, i * 2, 0)
    r.scale.y = 0.55
  }
  for (let i = 0; i < 5; i++) add(light, new THREE.CylinderGeometry(2.5 - (i + 1) * 0.2, 2.5 - i * 0.2, 4, 24), i % 2 ? red : white, 0, 4 + i * 4, 0)
  add(light, new THREE.CylinderGeometry(2.3, 2.3, 0.5, 24), rock, 0, 22.2, 0)
  add(light, new THREE.CylinderGeometry(1.15, 1.15, 2.2, 16), window_, 0, 23.5, 0)
  add(light, new THREE.ConeGeometry(1.9, 1.8, 24), red, 0, 25.5, 0)
  add(light, new THREE.BoxGeometry(6, 3.6, 4.4), white, 6.5, 3.4, 1)
  const roof = add(light, new THREE.ConeGeometry(4.6, 2.4, 4), red, 6.5, 6.4, 1)
  roof.rotation.y = Math.PI / 4
  add(light, new THREE.BoxGeometry(1, 1.2, 0.1), window_, 5.3, 3.6, 3.26)
  add(light, new THREE.BoxGeometry(1, 1.2, 0.1), window_, 7.7, 3.6, 3.26)
  light.position.set(-46, 0, -122)
  scene.add(light)

  // The sailing boat that gets tracked.
  const boat = new THREE.Group()
  const sail = (points, material) => add(boat, new THREE.ExtrudeGeometry(new THREE.Shape(points.map(p => new THREE.Vector2(...p))), { depth: 0.12, bevelEnabled: false }), material)
  sail([[-5, 1.7], [5.8, 1.9], [4.2, 0], [-4, 0]], white).scale.z = 14
  sail([[-5.05, 1.25], [5.5, 1.45], [5.7, 1.85], [-5.05, 1.65]], red).scale.z = 15
  sail([[0.5, 2.8], [0.5, 15.5], [-4.8, 3]], white)
  sail([[1.1, 2.8], [1.0, 13], [5.4, 2.5]], red)
  add(boat, new THREE.CylinderGeometry(0.1, 0.12, 15, 8), rock, 0.8, 8.6, 0)
  add(boat, new THREE.BoxGeometry(2.4, 1, 1.2), window_, -2, 2.2, 0.8)
  scene.add(boat)

  // Village lights along the shore, which come on at dusk.
  const dots = new THREE.InstancedMesh(new THREE.SphereGeometry(1, 6, 4), new THREE.ShaderMaterial({
    uniforms, transparent: true, depthWrite: false, blending: THREE.AdditiveBlending,
    vertexShader: 'void main(){ gl_Position = projectionMatrix * viewMatrix * modelMatrix * instanceMatrix * vec4(position, 1.); }',
    fragmentShader: 'uniform float night; void main(){ gl_FragColor = vec4(1., .72, .36, 1.) * smoothstep(.15, .9, night); }',
  }), 260)
  const place = new THREE.Object3D()
  for (let i = 0; i < 260; i++) {
    const r = Math.abs(Math.sin(i * 127.1) * 43758.5) % 1, q = Math.abs(Math.sin(i * 311.7) * 1543.2) % 1
    const a = Math.floor(r * 14) / 14 * Math.PI * 2 + (q - 0.5) * 0.24, far = 268 + 8 * r
    place.position.set(Math.sin(a) * far, 1.2 + (r * 37 % 1) * 9 * (1 - Math.abs(q - 0.5) * 2), -Math.cos(a) * far)
    place.scale.setScalar(0.5 + q * 0.5)
    place.updateMatrix()
    dots.setMatrixAt(i, place.matrix)
  }
  dots.frustumCulled = false
  scene.add(dots)

  const world = {
    scene, camera, boat,
    boatYaw: 8, boatSpeed: 0,
    // `time` in seconds moves the sea; `day` runs from 0, afternoon, to 1, night.
    set(time, day) {
      const k = Math.max(0, TIMES.findLastIndex(t => t.at <= day)), a = TIMES[k], b = TIMES[Math.min(k + 1, TIMES.length - 1)]
      const f = b === a ? 0 : (day - a.at) / (b.at - a.at), mix = name => a[name] + (b[name] - a[name]) * f
      for (const name of ['sky', 'low', 'sun', 'land', 'sea']) uniforms[name].value.lerpColors(a[name], b[name], f)
      const up = mix('up'), side = 0.3
      uniforms.sunAt.value.set(Math.sin(side) * Math.cos(up), Math.sin(up), -Math.cos(side) * Math.cos(up))
      uniforms.glow.value = mix('glow')
      uniforms.night.value = THREE.MathUtils.smoothstep(day, 0.62, 1)
      uniforms.time.value = time
      const yaw = THREE.MathUtils.degToRad(world.boatYaw)
      boat.position.set(Math.sin(yaw) * 84, 0.1 + Math.sin(time * 1.1) * 0.2, -Math.cos(yaw) * 84)
      boat.rotation.set(0, -yaw, Math.sin(time * 0.9) * 0.03)
    },
    // Degrees right and up, and the zoom and exposure that the remote asked for.
    aim(yaw, pitch, zoom = 1, ev = 0) {
      camera.rotation.set(THREE.MathUtils.degToRad(pitch), THREE.MathUtils.degToRad(-yaw), 0)
      camera.fov = 2 * THREE.MathUtils.radToDeg(Math.atan(Math.tan(THREE.MathUtils.degToRad(23)) / zoom))
      camera.updateProjectionMatrix()
      uniforms.exposure.value = 2 ** ev
    },
    // Where the boat is on the picture, from 0 to 1.
    boatOnPicture() {
      const p = new THREE.Vector3(boat.position.x, 7.6, boat.position.z).project(camera)
      return { x: p.x / 2 + 0.5, y: 0.5 - p.y / 2 }
    },
  }
  return world
}
