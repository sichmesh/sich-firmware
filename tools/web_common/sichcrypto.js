/* SICH login crypto: SHA-256, HMAC-SHA256, PBKDF2-HMAC-SHA256 (plain JS: the panel is served
   over http from the device, where the browser's own crypto.subtle is not available). */
var SC = (function () {
  var K = [0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2];
  var IV = [0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19];
  var W = new Int32Array(64);
  function comp(h, w) {            // one 64-byte block (w[0..15]) on state h -> new state
    var i, a, b, c, d, e, f, g, k, t1, t2, x, y;
    for (i = 16; i < 64; i++) {
      x = w[i - 15]; y = w[i - 2];
      w[i] = (w[i - 16] + ((x >>> 7 | x << 25) ^ (x >>> 18 | x << 14) ^ (x >>> 3)) + w[i - 7] + ((y >>> 17 | y << 15) ^ (y >>> 19 | y << 13) ^ (y >>> 10))) | 0;
    }
    a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; k = h[7];
    for (i = 0; i < 64; i++) {
      t1 = (k + ((e >>> 6 | e << 26) ^ (e >>> 11 | e << 21) ^ (e >>> 25 | e << 7)) + ((e & f) ^ (~e & g)) + K[i] + w[i]) | 0;
      t2 = (((a >>> 2 | a << 30) ^ (a >>> 13 | a << 19) ^ (a >>> 22 | a << 10)) + ((a & b) ^ (a & c) ^ (b & c))) | 0;
      k = g; g = f; f = e; e = (d + t1) | 0; d = c; c = b; b = a; a = (t1 + t2) | 0;
    }
    return [(h[0] + a) | 0, (h[1] + b) | 0, (h[2] + c) | 0, (h[3] + d) | 0, (h[4] + e) | 0, (h[5] + f) | 0, (h[6] + g) | 0, (h[7] + k) | 0];
  }
  // hash msg as a continuation of `pre` bytes already absorbed into state h
  function finish(h, pre, msg) {
    var l = msg.length, n = ((l + 9 + 63) >> 6) << 6, m = new Uint8Array(n), bits = (pre + l) * 8, i, j;
    m.set(msg); m[l] = 0x80;
    m[n - 4] = bits >>> 24; m[n - 3] = bits >>> 16; m[n - 2] = bits >>> 8; m[n - 1] = bits;
    m[n - 5] = Math.floor(bits / 4294967296);
    for (i = 0; i < n; i += 64) { for (j = 0; j < 16; j++) W[j] = m[i + 4 * j] << 24 | m[i + 4 * j + 1] << 16 | m[i + 4 * j + 2] << 8 | m[i + 4 * j + 3]; h = comp(h, W); }
    return h;
  }
  function bytes(h) { var o = new Uint8Array(32), i; for (i = 0; i < 8; i++) { o[4 * i] = h[i] >>> 24; o[4 * i + 1] = h[i] >>> 16; o[4 * i + 2] = h[i] >>> 8; o[4 * i + 3] = h[i]; } return o; }
  function sha256(msg) { return bytes(finish(IV, 0, msg)); }
  function keyStates(key) {
    if (key.length > 64) key = sha256(key);
    var ib = new Uint8Array(64), ob = new Uint8Array(64), i;
    for (i = 0; i < 64; i++) { var kb = i < key.length ? key[i] : 0; ib[i] = kb ^ 0x36; ob[i] = kb ^ 0x5c; }
    function st(b) { for (var j = 0; j < 16; j++) W[j] = b[4 * j] << 24 | b[4 * j + 1] << 16 | b[4 * j + 2] << 8 | b[4 * j + 3]; return comp(IV, W); }
    return [st(ib), st(ob)];
  }
  function hmac(key, msg) { var s = keyStates(key); return bytes(finish(s[1], 64, bytes(finish(s[0], 64, msg)))); }
  function pbkdf2(pass, salt, iter) {          // 32-byte key (one block)
    var s = keyStates(pass), m = new Uint8Array(salt.length + 4), i, j, u, t, h;
    m.set(salt); m[salt.length + 3] = 1;
    u = finish(s[1], 64, bytes(finish(s[0], 64, m)));
    t = u.slice();
    for (i = 1; i < iter; i++) {               // 2 blocks per round: the 32-byte message fits one padded block
      for (j = 0; j < 8; j++) W[j] = u[j];
      W[8] = 0x80000000; for (j = 9; j < 15; j++) W[j] = 0; W[15] = 768;
      h = comp(s[0], W);
      for (j = 0; j < 8; j++) W[j] = h[j];
      W[8] = 0x80000000; for (j = 9; j < 15; j++) W[j] = 0; W[15] = 768;
      u = comp(s[1], W);
      for (j = 0; j < 8; j++) t[j] ^= u[j];
    }
    return bytes(t);
  }
  function utf8(s) { return new TextEncoder().encode(s); }
  function pw(s) { return utf8(s.normalize ? s.normalize('NFC') : s); }   // the same bytes on every OS / keyboard
  function hex(b) { var s = '', i; for (i = 0; i < b.length; i++) s += (b[i] < 16 ? '0' : '') + b[i].toString(16); return s; }
  function unhex(s) { var o = new Uint8Array(s.length / 2), i; for (i = 0; i < o.length; i++) o[i] = parseInt(s.substr(2 * i, 2), 16); return o; }
  function rand(n) { var b = new Uint8Array(n); crypto.getRandomValues(b); return b; }
  // login proof for a challenge from GET /api/auth
  function proof(pass, a) {
    var dk = pbkdf2(pw(pass), unhex(a.salt), a.iter);
    return hex(hmac(dk, utf8('SICH-LOGIN:' + a.nonce)));
  }
  // password change body for POST /api/password
  function change(oldPass, newPass, a) {
    var od = pbkdf2(pw(oldPass), unhex(a.salt), a.iter), ns = rand(16), nd = pbkdf2(pw(newPass), ns, a.iter);
    var pad = hmac(od, utf8('SICH-PWMASK:' + a.nonce)), mask = new Uint8Array(32), i;
    for (i = 0; i < 32; i++) mask[i] = nd[i] ^ pad[i];
    var sh = hex(ns), mh = hex(mask);
    return { nonce: a.nonce, salt: sh, mask: mh, proof: hex(hmac(od, utf8('SICH-PWCHG:' + a.nonce + ':' + sh + ':' + mh))) };
  }
  return { sha256: sha256, hmac: hmac, pbkdf2: pbkdf2, hex: hex, unhex: unhex, utf8: utf8, proof: proof, change: change };
})();
if (typeof module !== 'undefined') module.exports = SC;
