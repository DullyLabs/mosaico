// One running copy of the remote's firmware screens: a finger, two buttons, and a picture from the camera.
import Remote from './remote.wasm.js'

export const PICTURE = { w: 352, h: 198 }
const SIZE = 480
const wide = new Uint32Array(65536)
for (let p = 0; p < 65536; p++) {
  const r = (p >> 11) * 255 / 31, g = (p >> 5 & 63) * 255 / 63, b = (p & 31) * 255 / 31
  wide[p] = 0xff000000 | Math.round(b) << 16 | Math.round(g) << 8 | Math.round(r)
}

export const MODE = { slow: 0, video: 1, timelapse: 2, photo: 5, panorama: 12 }

export async function startRemote({ mode = MODE.photo, speed = 30, heard }) {
  const module = { heard: (...said) => heard(...said) }
  const c = await Remote(module)
  c._start(mode, speed)
  const pixels = new Uint32Array(SIZE * SIZE)
  let spare = 0
  return {
    pixels: new Uint8Array(pixels.buffer),
    // Whether the screen changed.
    advance(seconds) {
      spare += seconds * 1000
      const ms = Math.floor(spare / 2) * 2
      spare -= ms
      if (!ms || !c._advance(ms)) return false
      const from = c.HEAPU16.subarray(c._screen() >> 1, (c._screen() >> 1) + SIZE * SIZE)
      for (let i = 0; i < from.length; i++) pixels[i] = wide[from[i]]
      return true
    },
    // `rgba` runs bottom row first, as WebGL reads it.
    picture(rgba) {
      const to = c.HEAPU16.subarray(c._camera_picture() >> 1)
      for (let y = 0; y < PICTURE.h; y++) for (let x = 0; x < PICTURE.w; x++) {
        const i = ((PICTURE.h - 1 - y) * PICTURE.w + x) * 4
        to[y * PICTURE.w + x] = rgba[i] >> 3 << 11 | rgba[i + 1] >> 2 << 5 | rgba[i + 2] >> 3
      }
      c._picture_ready()
    },
    finger: (x, y, down) => c._finger_at(Math.round(x), Math.round(y), down ? 1 : 0),
    ai: down => c._hold_ai(down ? 1 : 0),
    boot: () => c._press_boot(),
    intervalSpeed: rate => c._interval_speed(rate),
    tilting: on => c._tilting(on ? 1 : 0),
    tracked: (x, y, w, h) => c._tracked(x, y, w, h),
  }
}
