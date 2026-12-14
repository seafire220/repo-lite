// A stand-in board for the flashing page's check (flash_check.js), put into the page before it loads: navigator.serial
// with one port, a USB-to-UART bridge (as the 7B's CH343) to an ESP32-P4 that answers as its ROM loader, and then as
// Espressif's flasher stub, the parts of their protocol esptool-js uses: SLIP frames, the reset lines (RTS to EN, DTR
// to IO0, as the board's auto-reset circuit), sync, registers (the eFuses that say the chip's revision; the flash's
// id), the security info (the chip's id), uploading and starting the stub, the baud rate, erasing, writing compressed
// data, and the MD5 of what is in its flash (worked out by node, through window.__nodeMd5). window.__fakeBoardConfig
// sets it up: {revision: 301} (the chip's revision), silent (it never answers), busy (another program has the port),
// cancel (the owner closes the list of ports), noSerial (a browser without Web Serial).
(() => {
  const cfg = Object.assign({ revision: 301, silent: false, busy: false, cancel: false, noSerial: false }, window.__fakeBoardConfig || {});
  if (cfg.noSerial) {
    delete Navigator.prototype.serial;
    return;
  }
  const FLASH_SIZE = 32 << 20;
  const EFUSE_BLOCK1 = 0x5012d044, SPI_W0 = 0x5008d000 + 0x58;

  const base64 = (bytes) => {
    let text = "";
    for (let i = 0; i < bytes.length; i += 0x8000) text += String.fromCharCode.apply(null, bytes.subarray(i, i + 0x8000));
    return btoa(text);
  };
  const fromHex = (hex) => Uint8Array.from(hex.match(/../g), (h) => parseInt(h, 16));

  class Board {
    constructor(send) {
      this.send = send;
      this.flash = new Uint8Array(FLASH_SIZE).fill(0xff);
      for (let i = 0; i < 0x1000; i++) this.flash[0x9000 + i] = i & 0xff;   // settings from before, in the NVS
      this.mode = "app";
      this.dtr = false;
      this.rts = false;
      this.enLow = false;
      this.frame = [];
      this.inFrame = false;
      this.escape = false;
      this.queue = Promise.resolve();
      this.region = null;
      this.log = { erased: 0, regions: [], resetsToApp: 0, resetsToRom: 0, stubStarted: 0, baud: [], commands: 0 };
    }
    signals(s) {
      if ("dataTerminalReady" in s) this.dtr = s.dataTerminalReady;
      if ("requestToSend" in s) this.rts = s.requestToSend;
      const enLow = this.rts && !this.dtr;
      if (this.enLow && !enLow) setTimeout(() => this.boot(), 5);   // EN let go: the chip reads IO0 a moment later
      this.enLow = enLow;
    }
    boot() {
      if (cfg.silent) {
        this.mode = "silent";
        return;
      }
      if (this.dtr && !this.rts) {
        this.mode = "rom";
        this.log.resetsToRom++;
        this.text("ESP-ROM:esp32p4-eco2-20240710\r\nrst:0x1 (POWERON),boot:0x20f (DOWNLOAD(USB/UART0))\r\nwaiting for download\r\n");
      } else {
        this.mode = "app";
        this.log.resetsToApp++;
        this.text("ESP-ROM:esp32p4-eco2-20240710\r\nrst:0x1 (POWERON),boot:0x30f (SPI_FAST_FLASH_BOOT)\r\n");
      }
    }
    text(s) { this.send(new TextEncoder().encode(s)); }
    receive(bytes) {
      for (const b of bytes) {
        if (b === 0xc0) {
          if (this.inFrame && this.frame.length) {
            const frame = Uint8Array.from(this.frame);
            this.queue = this.queue.then(() => this.command(frame)).catch((e) => console.error("stand-in board:", e));
          }
          this.frame = [];
          this.inFrame = true;
          this.escape = false;
        } else if (this.inFrame) {
          if (this.escape) {
            this.frame.push(b === 0xdc ? 0xc0 : b === 0xdd ? 0xdb : b);
            this.escape = false;
          } else if (b === 0xdb) {
            this.escape = true;
          } else {
            this.frame.push(b);
          }
        }
      }
    }
    packet(body) {
      const out = [0xc0];
      for (const b of body) {
        if (b === 0xc0) out.push(0xdb, 0xdc);
        else if (b === 0xdb) out.push(0xdb, 0xdd);
        else out.push(b);
      }
      out.push(0xc0);
      this.send(Uint8Array.from(out));
    }
    reply(op, val, data) {
      const body = new Uint8Array(8 + data.length);
      body[0] = 1;
      body[1] = op;
      body[2] = data.length & 0xff;
      body[3] = data.length >> 8;
      new DataView(body.buffer).setUint32(4, val >>> 0, true);
      body.set(data, 8);
      this.packet(body);
    }
    register(addr) {
      const major = Math.floor(cfg.revision / 100), minor = cfg.revision % 100;
      if (addr === EFUSE_BLOCK1 + 8) return ((((major >> 2) & 1) << 23) | ((major & 3) << 4) | minor) >>> 0;
      if (addr === EFUSE_BLOCK1) return 0x56789abc;   // the MAC
      if (addr === EFUSE_BLOCK1 + 4) return 0x1234;
      if (addr === SPI_W0) return 0x1940ef;           // the flash's id: Winbond, 32 MB
      return 0;
    }
    async finishRegion() {
      const r = this.region;
      if (!r) return;
      this.region = null;
      const stream = new Blob(r.chunks).stream().pipeThrough(new DecompressionStream("deflate"));
      const data = new Uint8Array(await new Response(stream).arrayBuffer());
      this.flash.set(data.subarray(0, r.size), r.offset);
      this.log.regions.push({ offset: r.offset, size: data.length });
    }
    async command(frame) {
      if (this.mode !== "rom" && this.mode !== "stub") return;   // running a program, or not answering at all
      if (frame.length < 8 || frame[0] !== 0) return;
      this.log.commands++;
      const op = frame[1], size = frame[2] | (frame[3] << 8);
      const data = frame.slice(8, 8 + size);
      const word = (i) => new DataView(data.buffer, data.byteOffset, data.byteLength).getUint32(i, true);
      const ok = (val = 0, extra = new Uint8Array(0)) => {
        const d = new Uint8Array(extra.length + 2);   // what was asked for, then the status (0, 0: done)
        d.set(extra);
        this.reply(op, val, d);
      };
      switch (op) {
        case 0x08:   // SYNC: the ROM answers eight times, with a value that is not 0 (the stub's would be)
          for (let i = 0; i < 8; i++) ok(this.mode === "rom" ? 0x20120707 : 0);
          return;
        case 0x0a: return ok(this.register(word(0)));   // READ_REG
        case 0x09: return ok();                          // WRITE_REG
        case 0x14: {                                     // GET_SECURITY_INFO: flags, crypt count, purposes, chip id, API
          const info = new Uint8Array(20);
          new DataView(info.buffer).setUint32(12, 18, true);
          new DataView(info.buffer).setUint32(16, 3, true);
          return ok(0, info);
        }
        case 0x05: case 0x07: return ok();               // MEM_BEGIN, MEM_DATA (the stub, into RAM)
        case 0x06:                                       // MEM_END: the stub starts, and says so
          ok();
          if (this.mode === "rom") {
            this.mode = "stub";
            this.log.stubStarted++;
            setTimeout(() => this.packet(new TextEncoder().encode("OHAI")), 20);
          }
          return;
        case 0x0f: this.log.baud.push(word(0)); return ok();   // CHANGE_BAUDRATE
        case 0x0d: return ok();                                // SPI_ATTACH
        case 0xd0:                                             // ERASE_FLASH
          this.flash.fill(0xff);
          this.log.erased++;
          return ok();
        case 0x10:                                             // FLASH_DEFL_BEGIN: size, blocks, block size, offset
          await this.finishRegion();
          this.region = { size: word(0), offset: word(12), chunks: [] };
          return ok();
        case 0x11:                                             // FLASH_DEFL_DATA: length, sequence, 0, 0, data
          if (this.region) this.region.chunks.push(data.slice(16, 16 + word(0)));
          return ok();
        case 0x12:                                             // FLASH_DEFL_END
          await this.finishRegion();
          return ok();
        case 0x13: {                                           // SPI_FLASH_MD5: address, size
          await this.finishRegion();
          const hex = await window.__nodeMd5(base64(this.flash.subarray(word(0), word(0) + word(4))));
          return ok(0, this.mode === "stub" ? fromHex(hex) : new TextEncoder().encode(hex));
        }
        default:
          this.reply(op, 0, Uint8Array.from([1, 5]));          // a command this loader does not know
      }
    }
  }

  class FakePort extends EventTarget {
    constructor() {
      super();
      this.board = new Board((bytes) => this.push(bytes));
      this.readable = null;
      this.writable = null;
      this.controller = null;
      this.opened = 0;
      this.closed = 0;
    }
    getInfo() { return { usbVendorId: 0x1a86, usbProductId: 0x55d3 }; }   // a WCH CH343, as on the 7B
    async open(options) {
      if (cfg.busy) throw new DOMException("Failed to open serial port.", "NetworkError");
      if (this.readable) throw new DOMException("The port is already open.", "InvalidStateError");
      this.opened++;
      this.baud = options.baudRate;
      this.readable = new ReadableStream({ start: (c) => { this.controller = c; }, cancel: () => { this.controller = null; } });
      this.writable = new WritableStream({ write: (chunk) => this.board.receive(chunk) });
    }
    async close() {
      if (!this.readable) throw new DOMException("The port is already closed.", "InvalidStateError");
      try { if (this.controller) this.controller.close(); } catch (e) { /* already closed */ }
      this.controller = null;
      this.readable = null;
      this.writable = null;
      this.closed++;
    }
    async setSignals(s) { this.board.signals(s); }
    async getSignals() { return { dataCarrierDetect: false, clearToSend: false, ringIndicator: false, dataSetReady: false }; }
    push(bytes) {
      if (!this.controller) return;
      try { this.controller.enqueue(bytes); } catch (e) { /* closed meanwhile */ }
    }
  }

  const port = new FakePort();
  const serial = new EventTarget();
  serial.requestPort = async () => {
    if (cfg.cancel) throw new DOMException("No port selected by the user.", "NotFoundError");
    return port;
  };
  serial.getPorts = async () => [port];
  Object.defineProperty(Navigator.prototype, "serial", { get: () => serial, configurable: true });
  window.__fakeBoard = { port, board: port.board, cfg };
})();
