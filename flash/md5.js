// MD5 (RFC 1321), Lite's own, for esptool-js to check what it wrote: after each part the board's flasher reports the
// MD5 of what is now in its flash, and esptool-js compares it with this one of the file. (A check against damage on
// the way, not a signature: the firmware's own SHA-256 is checked before anything is sent, against the manifest.)

const SHIFTS = [7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21];
const K = new Uint32Array(64);
for (let i = 0; i < 64; i++) K[i] = Math.floor(Math.abs(Math.sin(i + 1)) * 4294967296) >>> 0;

// The hex MD5 of `bytes` (a Uint8Array).
export function md5(bytes) {
  const n = bytes.length;
  const total = (((n + 8) >>> 6) << 6) + 64;   // the message, 0x80, zeros, and its length in bits: a whole of 64 bytes
  const buffer = new Uint8Array(total);
  buffer.set(bytes);
  buffer[n] = 0x80;
  const view = new DataView(buffer.buffer);
  const bits = n * 8;
  view.setUint32(total - 8, bits >>> 0, true);
  view.setUint32(total - 4, Math.floor(bits / 4294967296) >>> 0, true);
  let a0 = 0x67452301, b0 = 0xefcdab89, c0 = 0x98badcfe, d0 = 0x10325476;
  const M = new Uint32Array(16);
  for (let offset = 0; offset < total; offset += 64) {
    for (let i = 0; i < 16; i++) M[i] = view.getUint32(offset + 4 * i, true);
    let A = a0, B = b0, C = c0, D = d0;
    for (let i = 0; i < 64; i++) {
      let F, g;
      if (i < 16) { F = (B & C) | (~B & D); g = i; }
      else if (i < 32) { F = (D & B) | (~D & C); g = (5 * i + 1) & 15; }
      else if (i < 48) { F = B ^ C ^ D; g = (3 * i + 5) & 15; }
      else { F = C ^ (B | ~D); g = (7 * i) & 15; }
      F = (F + A + K[i] + M[g]) >>> 0;
      const s = SHIFTS[(i >>> 4) * 4 + (i & 3)];
      A = D;
      D = C;
      C = B;
      B = (B + ((F << s) | (F >>> (32 - s)))) >>> 0;
    }
    a0 = (a0 + A) >>> 0;
    b0 = (b0 + B) >>> 0;
    c0 = (c0 + C) >>> 0;
    d0 = (d0 + D) >>> 0;
  }
  let out = "";
  for (const word of [a0, b0, c0, d0])
    for (let i = 0; i < 4; i++) out += ((word >>> (8 * i)) & 0xff).toString(16).padStart(2, "0");
  return out;
}
