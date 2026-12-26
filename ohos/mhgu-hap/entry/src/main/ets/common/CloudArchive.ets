// 云存档的「打包 + 上传」公共部分：Cloud 页（手动备份上传）和启动器（存档完成后的自动提示）共用。
// ZIP 格式与安卓 ZipExporter 一致：单个未压缩的 `system` 条目，5,159,900 字节（0x4eb8bc）。
import { fileIo as fs } from '@kit.CoreFileKit';
import { util } from '@kit.ArkTS';
import mhgu from 'libmhgu.so';
import zlib from '@ohos.zlib';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { WebDavClient } from './WebDav';
import { SIZE_MHXX } from './SaveConvert';

const DECODER: util.TextDecoder = new util.TextDecoder();

// MHGU 存档的固定大小（runtime/services/fs.c 与安卓 SaveConverter.SIZE_MHGU 同值）
export const MHGU_SAVE_SIZE: number = 5159100;
// 安卓 CloudCore.FOLDER_MHGU
export const CLOUD_FOLDER_MHGU: string = 'MHGU';

export class ZipFormatError extends Error {}

function stamp(): string {
  const d: Date = new Date();
  const p: (n: number) => string = (n: number): string => n.toString().padStart(2, '0');
  return '' + d.getFullYear() + p(d.getMonth() + 1) + p(d.getDate()) + '-' + p(d.getHours())
    + p(d.getMinutes()) + p(d.getSeconds());
}

// 上传文件名：Relink_MHGU_<毫秒>.zip（各平台统一前缀；XTH 的 OHOS_/Android_/PC_ 与无前缀旧包仍可列出/下载）
export function snapshotName(): string {
  return 'Relink_' + CLOUD_FOLDER_MHGU + '_' + Date.now() + '.zip';
}

// 手动备份用的时间戳文件名
export function backupName(): string {
  return CLOUD_FOLDER_MHGU + '_' + stamp() + '.zip';
}

const ZIP_TITLE: string = '0100770008DD8000';

// 安卓 SaveArchive.classify：只接受根目录 system/system_backup/目录，或 0100770008DD8000/ 下同名项；
// 其余名称、路径穿越（..）、绝对路径、NUL/反斜杠/冒号一律拒绝。
function classifyEntry(name: string): string {
  if (name.length === 0) throw new ZipFormatError('压缩包里有意外的文件（unexpected file）：空名称。');
  if (name.indexOf('\0') >= 0 || name.indexOf('\\') >= 0 || name.indexOf(':') >= 0 || name.startsWith('/')) {
    throw new ZipFormatError('压缩包里的路径不安全（unsafe）：' + name);
  }
  const parts: string[] = name.split('/');
  for (const seg of parts) {
    if (seg === '..') throw new ZipFormatError('压缩包里的路径不安全（unsafe）：' + name);
  }
  if (parts.length === 1) {
    if (parts[0] === 'system') return 'system';
    if (parts[0] === 'system_backup') return 'backup';
    if (parts[0] === '') return 'dir';
  } else if (parts.length === 2 && parts[0] === ZIP_TITLE) {
    if (parts[1] === 'system') return 'system';
    if (parts[1] === 'system_backup') return 'backup';
    if (parts[1] === '') return 'dir';
  }
  throw new ZipFormatError('压缩包里有意外的文件（unexpected file）：' + name);
}

export class SaveArchive {
  readonly bytes: Uint8Array;

  constructor(data: Uint8Array) {
    this.bytes = data;
  }

  // 读存档并打成只含 system 的未压缩 ZIP
  static async fromFile(path: string): Promise<SaveArchive> {
    const f: fs.File = fs.openSync(path, fs.OpenMode.READ_ONLY);
    try {
      const info: fs.Stat = fs.statSync(f.fd);
      if (info.size > 64 * 1024 * 1024) throw new Error('存档太大，拒绝打包（上限 64 MiB）');
      const local: Uint8Array = SaveArchive.localHeader();
      const central: Uint8Array = SaveArchive.centralHeader();
      const eocd: Uint8Array = SaveArchive.eocd();
      const out: Uint8Array = new Uint8Array(local.length + info.size + central.length + eocd.length);
      const buf: Uint8Array = new Uint8Array(info.size);
      let off: number = 0;
      while (off < info.size) {
        // fs.readSync 的 offset 是「文件里的读取位置」，写入总是从传入 buffer 的开头开始 ——
        // 直接对整块 buf 循环读会每轮覆盖前 1MB（存档数据被搅乱 →「不支持此存档版本」）。
        // 所以每轮读进新的分块 buffer，再 set 到目标偏移。
        const chunk: ArrayBuffer = new ArrayBuffer(Math.min(1 << 20, info.size - off));
        const n: number = fs.readSync(f.fd, chunk, { offset: off, length: chunk.byteLength });
        if (n <= 0) break;
        buf.set(new Uint8Array(chunk, 0, n), off);
        off += n;
      }
      if (off !== info.size) throw new Error('读取存档不完整');
      const crc: number = SaveArchive.crc32(buf);
      SaveArchive.u32(local, 14, crc);
      SaveArchive.u32(local, 18, info.size);
      SaveArchive.u32(local, 22, info.size);
      out.set(local, 0);   // 必须在填完 crc/大小之后拷贝（之前先拷后填 → 本地头 CRC/大小全 0）
      out.set(buf, local.length);
      SaveArchive.u32(central, 16, crc);
      SaveArchive.u32(central, 20, info.size);
      SaveArchive.u32(central, 24, info.size);
      SaveArchive.u32(central, 42, 0);  // 本地头偏移：本地头就在文件开头（偏移 0），此前错写成 local.length
      out.set(central, local.length + info.size);
      // EOCD 字段（ZIP 规范）：12-15 = 中央目录大小；16-19 = 中央目录偏移；20-21 = 注释长度（0，默认即 0）。
      // 此前错位：12 从没写、16 写了 local.length（少加 info.size）、20 写了个大数（把 commentLen 弄脏）。
      SaveArchive.u32(eocd, 12, central.length);
      SaveArchive.u32(eocd, 16, local.length + info.size);
      out.set(eocd, local.length + info.size + central.length);
      return new SaveArchive(out);
    } finally {
      fs.closeSync(f.fd);
    }
  }

  // 内存里的存档数据直接打包（安卓 ZipExporter.pack 的等价；Cloud 页备份用）
  static fromBytes(data: Uint8Array): SaveArchive {
    return new SaveArchive(SaveArchive.packRaw(data));
  }

  private static packRaw(buf: Uint8Array): Uint8Array {
    const size: number = buf.length;
    const local: Uint8Array = SaveArchive.localHeader();
    const central: Uint8Array = SaveArchive.centralHeader();
    const eocd: Uint8Array = SaveArchive.eocd();
    const out: Uint8Array = new Uint8Array(local.length + size + central.length + eocd.length);
    const crc: number = SaveArchive.crc32(buf);
    SaveArchive.u32(local, 14, crc);
    SaveArchive.u32(local, 18, size);
    SaveArchive.u32(local, 22, size);
    out.set(local, 0);   // 必须在填完 crc/大小之后拷贝
    out.set(buf, local.length);
    SaveArchive.u32(central, 16, crc);
    SaveArchive.u32(central, 20, size);
    SaveArchive.u32(central, 24, size);
    SaveArchive.u32(central, 42, 0);
    out.set(central, local.length + size);
    SaveArchive.u32(eocd, 12, central.length);
    SaveArchive.u32(eocd, 16, local.length + size);
    out.set(eocd, local.length + size + central.length);
    return out;
  }

  // 解开 ZIP 取 system（对齐安卓 SaveArchive.extractEntry：名称白名单、单 system、CRC 校验、
  // 加密位拒绝、EOCD 计数一致；接受 MHGU 5,159,100 与 MHXX 4,726,152 两种大小）
  // 中央目录里有没有 deflate（method 8）的条目。有的话 zipInflate（dlsym core 里的 zlib）
  // 会在主线程 SIGSEGV（实测，地址固定），改走系统 @ohos.zlib 解压整个包再取 system。
  static hasDeflateEntry(data: Uint8Array): boolean {
    if (data == null || data.length < 22) return false;
    const dv: DataView = new DataView(data.buffer, data.byteOffset, data.byteLength);
    let eocd: number = -1;
    for (let i: number = data.length - 22; i >= 0 && i >= data.length - 65557; i--) {
      if (dv.getUint32(i, true) === 0x06054b50) { eocd = i; break; }
    }
    if (eocd < 0) return false;
    const count: number = dv.getUint16(eocd + 10, true);
    let p: number = dv.getUint32(eocd + 16, true);
    for (let i: number = 0; i < count && p + 46 <= data.length; i++) {
      if (dv.getUint32(p, true) !== 0x02014b50) break;
      if (dv.getUint16(p + 10, true) === 8) return true;
      const nameLen: number = dv.getUint16(p + 28, true);
      const extraLen: number = dv.getUint16(p + 30, true);
      const commentLen: number = dv.getUint16(p + 32, true);
      p += 46 + nameLen + extraLen + commentLen;
    }
    return false;
  }

  // 系统 zlib 解压整个 zip 到 dir，读回 system 条目（官方 @ohos.zlib，不经 dlsym）。
  static async extractSystemViaKit(raw: Uint8Array, cacheDir: string): Promise<Uint8Array> {
    const base: string = cacheDir + '/dl-' + Date.now();
    fs.mkdirSync(base, true);
    const zipPath: string = base + '/in.zip';
    const outDir: string = base + '/out';
    fs.mkdirSync(outDir, true);
    const f: fs.File = fs.openSync(zipPath, fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
    fs.writeSync(f.fd, raw.slice().buffer);
    fs.closeSync(f.fd);
    try {
      await zlib.decompressFile(zipPath, outDir);
    } catch (e1) {
      throw e1 as Error;
    }
    let names: string[] = [];
    try { names = fs.listFileSync(outDir); } catch (e2) { names = ['<list failed>']; }
    const sf: fs.File = fs.openSync(outDir + '/system', fs.OpenMode.READ_ONLY);
    const st: fs.Stat = fs.statSync(sf.fd);
    const buf: ArrayBuffer = new ArrayBuffer(st.size);
    fs.readSync(sf.fd, buf);
    fs.closeSync(sf.fd);
    return new Uint8Array(buf);
  }

  static parse(data: Uint8Array, wantEntry: string): Uint8Array {
    if (data == null || data.length === 0) throw new ZipFormatError('压缩包是空的（ZIP）。');
    if (data.length > 16 * 1024 * 1024) throw new ZipFormatError('压缩包太大（ZIP）：上限 16 MiB。');
    const dv: DataView = new DataView(data.buffer, data.byteOffset, data.byteLength);
    let eocd: number = -1;
    for (let i: number = data.length - 22; i >= 0 && i >= data.length - 65557; i--) {
      if (dv.getUint32(i, true) === 0x06054b50) { eocd = i; break; }
    }
    if (eocd < 0) throw new ZipFormatError('不是 ZIP 文件（未找到 EOCD）');
    const count: number = dv.getUint16(eocd + 10, true);
    if (count > 128) throw new ZipFormatError('ZIP 条目过多');
    let p: number = dv.getUint32(eocd + 16, true);
    let system: Uint8Array | null = null;
    for (let i: number = 0; i < count; i++) {
      if (p + 46 > data.length || dv.getUint32(p, true) !== 0x02014b50) {
        throw new ZipFormatError('ZIP 中央目录损坏');
      }
      const flags: number = dv.getUint16(p + 8, true);
      const method: number = dv.getUint16(p + 10, true);
      const comp: number = dv.getUint32(p + 20, true);
      const size: number = dv.getUint32(p + 24, true);
      const nameLen: number = dv.getUint16(p + 28, true);
      const extraLen: number = dv.getUint16(p + 30, true);
      const commentLen: number = dv.getUint16(p + 32, true);
      const name: string = DECODER.decodeToString(data.subarray(p + 46, p + 46 + nameLen));
      const lh: number = dv.getUint32(p + 42, true);
      const kind: string = classifyEntry(name);
      if (kind === 'system') {
        if (system !== null) throw new ZipFormatError('压缩包里有多个 system 文件（more than one）。');
        if ((flags & 1) !== 0) throw new ZipFormatError('压缩包里的 system 是加密的（unsupported）');
        if (method !== 0 && method !== 8) throw new ZipFormatError('只接受未压缩或 deflate 的 system 条目');
        if (method === 0 && comp !== size) throw new ZipFormatError('只接受未压缩的 system 条目');
        if (size !== MHGU_SAVE_SIZE && size !== SIZE_MHXX) throw new ZipFormatError('system 大小不对（' + size + ' 字节）');
        if (lh + 30 > data.length || dv.getUint32(lh, true) !== 0x04034b50) throw new ZipFormatError('ZIP 本地头损坏');
        const lFlags: number = dv.getUint16(lh + 6, true);
        if ((lFlags & 1) !== 0) throw new ZipFormatError('压缩包里的 system 是加密的（unsupported）');
        const lnLen: number = dv.getUint16(lh + 26, true);
        const lxLen: number = dv.getUint16(lh + 28, true);
        const lname: string = DECODER.decodeToString(data.subarray(lh + 30, lh + 30 + lnLen));
        if (lname !== name) throw new ZipFormatError('ZIP 本地头与中央目录名称不一致');
        const start: number = lh + 30 + lnLen + lxLen;
        if (start + comp > data.length) throw new ZipFormatError('ZIP 数据越界');
        const packed: Uint8Array = data.slice(start, start + comp);
        let plain: Uint8Array;
        if (method === 8) {
          const ab: ArrayBuffer = new ArrayBuffer(packed.byteLength);
          new Uint8Array(ab).set(packed);
          const outAb: ArrayBuffer = mhgu.zipInflate(ab, size);   // 带输出上限（防 zip bomb）
          plain = new Uint8Array(outAb);
          if (plain.length !== size) throw new ZipFormatError('deflate 解压长度不符');
        } else {
          plain = packed;
        }
        // CRC-32 校验（安卓 ZipInputStream 同样校验）
        const crcWant: number = dv.getUint32(p + 16, true);
        const crcGot: number = SaveArchive.crc32(plain);
        if (crcWant !== crcGot) throw new ZipFormatError('system 的 CRC-32 校验失败');
        system = plain;
      }
      p += 46 + nameLen + extraLen + commentLen;
    }
    if (p < eocd && dv.getUint32(p, true) === 0x02014b50) throw new ZipFormatError('EOCD 条目数与中央目录不符');
    if (system === null) throw new ZipFormatError('ZIP 里没有 ' + wantEntry + ' 条目');
    return system;
  }

  private static localHeader(): Uint8Array {
    const a: Uint8Array = new Uint8Array(30 + 6);
    const v: DataView = new DataView(a.buffer);
    v.setUint32(0, 0x04034b50, true);
    v.setUint16(4, 20, true);
    v.setUint16(6, 0, true);
    v.setUint16(8, 0, true);   // stored
    v.setUint16(10, 0, true);
    v.setUint16(12, 0x21, true);  // 1980-01-01
    v.setUint16(14, 0, true);
    v.setUint32(18, 0, true);  // crc, filled later
    v.setUint32(22, 0, true);
    v.setUint16(26, 6, true);  // nameLen（ZIP 规范 26-27；此前错位成 26=0/28=6 导致解析出空名称条目）
    v.setUint16(28, 0, true);  // extraLen
    a.set([0x73, 0x79, 0x73, 0x74, 0x65, 0x6d], 30);  // "system"
    return a;
  }

  private static centralHeader(): Uint8Array {
    const a: Uint8Array = new Uint8Array(46 + 6);
    const v: DataView = new DataView(a.buffer);
    v.setUint32(0, 0x02014b50, true);
    v.setUint16(4, 20, true);
    v.setUint16(6, 20, true);
    v.setUint16(8, 0, true);
    v.setUint16(10, 0, true);
    v.setUint16(12, 0, true);
    v.setUint16(14, 0x21, true);
    v.setUint16(16, 0, true);
    v.setUint32(20, 0, true);
    v.setUint32(24, 0, true);
    v.setUint16(28, 6, true);  // nameLen（规范 28-29）
    v.setUint16(30, 0, true);  // extraLen（30-31）
    v.setUint16(32, 0, true);  // commentLen（32-33）
    v.setUint16(34, 0, true);  // disk start
    v.setUint16(36, 0, true);  // internal attrs
    v.setUint32(38, 0, true);  // external attrs
    v.setUint32(42, 0, true);  // local header offset
    a.set([0x73, 0x79, 0x73, 0x74, 0x65, 0x6d], 46);
    return a;
  }

  private static eocd(): Uint8Array {
    const a: Uint8Array = new Uint8Array(22);
    const v: DataView = new DataView(a.buffer);
    v.setUint32(0, 0x06054b50, true);
    v.setUint16(8, 1, true);
    v.setUint16(10, 1, true);
    return a;
  }

  private static u32(a: Uint8Array, off: number, value: number): void {
    // 纯下标写（小端）：不能用 new DataView(a.buffer)——跨函数返回的 Uint8Array 在方舟
    // 运行时里 .buffer 的 viewSize 可能与 .length 不一致，DataView 构造直接抛
    // "getIndex +elementSize > viewSize"（备份并上传闪断的根因，2026-12-22 堆栈实锤）。
    a[off] = value & 0xff;
    a[off + 1] = (value >>> 8) & 0xff;
    a[off + 2] = (value >>> 16) & 0xff;
    a[off + 3] = (value >>> 24) & 0xff;
  }

  private static crc32(data: Uint8Array): number {
    let crc: number = 0xFFFFFFFF;
    for (let i: number = 0; i < data.length; i++) {
      crc ^= data[i];
      for (let k: number = 0; k < 8; k++) {
        crc = (crc >>> 1) ^ (0xEDB88320 & (-(crc & 1)));
      }
    }
    return (crc ^ 0xFFFFFFFF) >>> 0;
  }
}

// 把当前存档打包上传到 /MH存档/MHGU，返回上传的文件名。
export async function uploadSave(client: WebDavClient, systemPath: string, name: string): Promise<string> {
  const zip: SaveArchive = await SaveArchive.fromFile(systemPath);
  await client.upload(CLOUD_FOLDER_MHGU, name, zip.bytes);
  return name;
}

// 上传一份已校验的内存快照（自动云存档提示用：native cloudSnapshot 在互斥保护下返回的不可变字节）。
export async function uploadSnapshot(client: WebDavClient, data: Uint8Array, name: string): Promise<string> {
  const zip: SaveArchive = SaveArchive.fromBytes(data);
  await client.upload(CLOUD_FOLDER_MHGU, name, zip.bytes);
  return name;
}
