// 云存档事务核心（安卓 CloudCore.java 的 OHOS 移植）：暂存 pending + 下次启动应用。
//
// 安卓的语义：下载不碰活存档，先校验→写 MHGUCloud/pending（system + restore.journal）；
// 下次启动（游戏读存档前）applyPending：核对 slot 与 sha256 没变 → 备份当前存档到
// MHGUCloud/backups/<stamp>/ → 写入 system 和 system_backup → 删 journal/pending。
// 任一步不满足就写 pending/failed-<stamp>.txt 并把存档放着不动。
import { fileIo as fs } from '@kit.CoreFileKit';
import { util } from '@kit.ArkTS';
import { cryptoFramework } from '@kit.CryptoArchitectureKit';
import { SIZE_MHGU } from './SaveConvert';

const STATE: string = 'MHGUCloud';
const PENDING: string = 'pending';
const BACKUPS: string = 'backups';
const JOURNAL: string = 'restore.journal';
const SYSTEM: string = 'system';
const SYSTEM_BACKUP: string = 'system_backup';
const MAX_LIVE: number = 8 * 1024 * 1024;

const ENC: util.TextEncoder = new util.TextEncoder();
const DEC: util.TextDecoder = new util.TextDecoder('utf-8');
const B64: util.Base64Helper = new util.Base64Helper();

export function stateDir(home: string): string { return home + '/' + STATE; }
export function pendingDir(home: string): string { return stateDir(home) + '/' + PENDING; }
export function journalPath(home: string): string { return pendingDir(home) + '/' + JOURNAL; }
export function pendingSavePath(home: string): string { return pendingDir(home) + '/' + SYSTEM; }
export function backupsDir(home: string): string { return stateDir(home) + '/' + BACKUPS; }

function exists(p: string): boolean {
  try { return fs.accessSync(p); } catch (e) { return false; }
}

export function hasPending(home: string): boolean {
  return home.length > 0 && exists(journalPath(home)) && exists(pendingSavePath(home));
}

/** 最新的 failed-*.txt 文本（为什么上次暂存恢复被拒），没有则 null。 */
export function latestFailureNote(home: string): string | null {
  try {
    const dir: string = pendingDir(home);
    if (!exists(dir)) return null;
    const names: string[] = fs.listFileSync(dir);
    let best: string = '';
    let bestMtime: number = -1;
    for (const n of names) {
      if (!n.startsWith('failed-') || !n.endsWith('.txt')) continue;
      try {
        const st: fs.Stat = fs.statSync(dir + '/' + n);
        if (st.mtime > bestMtime) { bestMtime = st.mtime; best = n; }
      } catch (e) { /* skip */ }
    }
    if (best.length === 0) return null;
    const text: string = fs.readTextSync(dir + '/' + best).trim();
    return text.length === 0 ? null : text;
  } catch (e) {
    return null;
  }
}

export function sha256(data: Uint8Array): string {
  const md: cryptoFramework.Md = cryptoFramework.createMd('SHA256');
  md.updateSync({ data: data });
  const out: cryptoFramework.DataBlob = md.digestSync();
  let s: string = '';
  for (let i: number = 0; i < out.data.length; i++) {
    s += out.data[i].toString(16).padStart(2, '0');
  }
  return s;
}

function mkdirs(dir: string): void {
  try { if (!exists(dir)) fs.mkdirSync(dir, true); } catch (e) { /* best effort */ }
}

/** writeAtomic：先写 .tmp 再 rename 替换（安卓 writeAtomic 的简化版）。 */
export function writeAtomic(target: string, data: Uint8Array): void {
  const tmp: string = target + '.tmp';
  const f: fs.File = fs.openSync(tmp, fs.OpenMode.CREATE | fs.OpenMode.WRITE_ONLY | fs.OpenMode.TRUNC);
  try {
    let off: number = 0;
    while (off < data.length) {
      // fs.writeSync 的 offset 是「文件里的写入位置」，数据总是从传入 buffer 的开头开始写 ——
      // 直接对整块 buffer 循环写会每轮把开头 1MB 重写到新偏移（5MB 存档被写成重复块 → 读档乱、闪退）。
      // 每轮切出独立的 chunk buffer，再按文件偏移写入。
      const chunkLen: number = Math.min(1 << 20, data.length - off);
      const chunk: ArrayBuffer = data.buffer.slice(data.byteOffset + off, data.byteOffset + off + chunkLen);
      const n: number = fs.writeSync(f.fd, chunk, { offset: off, length: chunkLen });
      if (n <= 0) throw new Error('写入失败（磁盘空间不足？）');
      off += n;
    }
  } finally {
    try { fs.closeSync(f.fd); } catch (e2) { /* ignore */ }
  }
  try { fs.renameSync(tmp, target); } catch (e) {
    try { fs.unlinkSync(target); } catch (e1) { /* ignore */ }
    fs.renameSync(tmp, target);
  }
}

export function readIfExists(file: string): Uint8Array | null {
  try {
    if (!exists(file)) return null;
    const st: fs.Stat = fs.statSync(file);
    if (st.size > MAX_LIVE) throw new Error('文件大小异常（' + file + '）。');
    return readWhole(file);
  } catch (e) {
    throw e as Error;
  }
}

export function readWhole(path: string): Uint8Array {
  const f: fs.File = fs.openSync(path, fs.OpenMode.READ_ONLY);
  try {
    const size: number = fs.statSync(f.fd).size;
    const buf: Uint8Array = new Uint8Array(size);
    let off: number = 0;
    while (off < size) {
      const chunk: ArrayBuffer = new ArrayBuffer(Math.min(1 << 20, size - off));
      const n: number = fs.readSync(f.fd, chunk, { offset: off, length: chunk.byteLength });
      if (n <= 0) break;
      buf.set(new Uint8Array(chunk, 0, n), off);
      off += n;
    }
    return buf.subarray(0, off);
  } finally {
    fs.closeSync(f.fd);
  }
}

/** 写一条 failed-<stamp>.txt 说明这次暂存恢复为什么被拒（安卓 CloudCore.fail）。 */
export function fail(home: string, reason: string): void {
  try {
    const dir: string = pendingDir(home);
    mkdirs(dir);
    const d: Date = new Date();
    const p: (n: number) => string = (n: number): string => n.toString().padStart(2, '0');
    const stamp: string = '' + d.getFullYear() + p(d.getMonth() + 1) + p(d.getDate()) + '-'
      + p(d.getHours()) + p(d.getMinutes()) + p(d.getSeconds()) + '-'
      + d.getMilliseconds().toString().padStart(3, '0');
    writeAtomic(dir + '/failed-' + stamp + '.txt', ENC.encode(reason));
  } catch (e) { /* ignore */ }
  // 安卓 CloudCore.fail 同款：拒绝即销毁待应用的暂存，只留 failed 记录 ——
  // 否则 hasPending 永久为真、每次启动重复失败、recover 页一直显示「已暂存」。
  try { fs.unlinkSync(journalPath(home)); } catch (e1) { /* ignore */ }
  try { fs.unlinkSync(pendingSavePath(home)); } catch (e2) { /* ignore */ }
}

function stampS(): string {
  const d: Date = new Date();
  const p: (n: number) => string = (n: number): string => n.toString().padStart(2, '0');
  return '' + d.getFullYear() + p(d.getMonth() + 1) + p(d.getDate()) + '-'
    + p(d.getHours()) + p(d.getMinutes()) + p(d.getSeconds()) + '-'
    + d.getMilliseconds().toString().padStart(3, '0');
}

/** 备份当前存档对到 MHGUCloud/backups/<stamp>/（安卓 CloudCore.backup）。 */
export function backupLive(home: string, system: Uint8Array | null, backup: Uint8Array | null): void {
  const root: string = backupsDir(home);
  mkdirs(root);
  let base: string = stampS();
  let keep: string = root + '/' + base;
  for (let i: number = 2; exists(keep) && i < 1000; i++) keep = root + '/' + base + '-' + i;
  mkdirs(keep);
  if (system !== null) writeAtomic(keep + '/' + SYSTEM, system);
  if (backup !== null) writeAtomic(keep + '/' + SYSTEM_BACKUP, backup);
}

export interface StageResult { ok: boolean; reason: string; }

/**
 * 把校验过的 save 写为 pending（不碰活存档）。写 restore.journal：
 *   version=1\nslot=<base64url(slot)>\nsha256=<活 system 的 sha256 或 ->\n
 */
export function stage(home: string, slot: string, save: Uint8Array): void {
  requireMhguSave(save);  // 安卓 stage 的第一行：先 requireMhgu 再落盘
  mkdirs(pendingDir(home));
  writeAtomic(pendingSavePath(home), save);
  const live: Uint8Array | null = readIfExists(slot + '/' + SYSTEM);
  const hash: string = live === null ? '-' : sha256(live);
  const slotB64: string = B64.encodeToStringSync(ENC.encode(slot));
  const text: string = 'version=1\nslot=' + slotB64 + '\nsha256=' + hash + '\n';
  writeAtomic(journalPath(home), ENC.encode(text));
}

function valueOf(text: string, prefix: string): string | null {
  const lines: string[] = text.split('\n');
  for (const line of lines) {
    if (line.startsWith(prefix)) return line.substring(prefix.length);
  }
  return null;
}

/**
 * 下次启动（游戏读存档前）应用暂存。返回 true=应用了；false=无暂存；抛错=被拒（活存档不动）。
 * 与安卓 CloudCore.applyPending(File, File) 同序：journal → slot → .mhgu-commit → sha256 →
 * pending 校验 → backup → 再核 sha256 → 写 system/system_backup → 清理。
 */
export function applyPending(home: string, slot: string): boolean {
  if (!hasPending(home)) return false;
  let recordedSlot: string = '';
  let recordedHash: string = '';
  try {
    const text: string = DEC.decodeToString(readWhole(journalPath(home)));
    const slotValue: string | null = valueOf(text, 'slot=');
    const hashValue: string | null = valueOf(text, 'sha256=');
    if (!text.startsWith('version=1\n') || slotValue === null || hashValue === null) {
      throw new Error('invalid journal');
    }
    recordedSlot = DEC.decodeToString(B64.decodeSync(slotValue));
    recordedHash = hashValue;
  } catch (e) {
    fail(home, '暂存记录已损坏（journal），未恢复：' + (e as Error).message);
    throw new Error('暂存记录已损坏（journal），未恢复。');
  }
  if (slot !== recordedSlot) {
    fail(home, '存档文件夹已改变（folder），未恢复。下载时是 ' + recordedSlot + '，现在是 ' + slot + '。');
    throw new Error('存档文件夹已改变（folder），未恢复。');
  }
  if (exists(slot + '/' + SYSTEM + '.mhgu-commit') || exists(slot + '/' + SYSTEM_BACKUP + '.mhgu-commit')) {
    throw new Error('上一次游戏保存尚未完成（commit），暂不恢复；请重新启动后再试。');
  }
  const live: Uint8Array | null = readIfExists(slot + '/' + SYSTEM);
  const liveHash: string = live === null ? '-' : sha256(live);
  if (liveHash !== recordedHash) {
    fail(home, '存档在下载后已被游戏改写（changed），未覆盖。');
    throw new Error('存档在下载后已被游戏改写（changed），未覆盖。');
  }
  let save: Uint8Array | null = null;
  try {
    save = readIfExists(pendingSavePath(home));
    if (save === null) throw new Error('暂存文件不见了（missing）。');
    requireMhguSave(save);
  } catch (e) {
    fail(home, '暂存的存档无效（invalid），未恢复：' + (e as Error).message);
    throw new Error('暂存的存档无效（invalid），未恢复。');
  }
  const liveBackup: Uint8Array | null = readIfExists(slot + '/' + SYSTEM_BACKUP);
  if (live !== null || liveBackup !== null) backupLive(home, live, liveBackup);
  const latest: Uint8Array | null = readIfExists(slot + '/' + SYSTEM);
  const latestHash: string = latest === null ? '-' : sha256(latest);
  if (latestHash !== recordedHash) {
    fail(home, '存档在恢复过程中被改写（changed），未覆盖。');
    throw new Error('存档在恢复过程中被改写（changed），未覆盖。');
  }
  mkdirs(slot);
  writeAtomic(slot + '/' + SYSTEM, save);
  writeAtomic(slot + '/' + SYSTEM_BACKUP, save);
  try { fs.unlinkSync(journalPath(home)); } catch (e) { /* ignore */ }
  try { fs.unlinkSync(pendingSavePath(home)); } catch (e) { /* ignore */ }
  try {
    const left: string[] = fs.listFileSync(pendingDir(home));
    if (left.length === 0) fs.rmdirSync(pendingDir(home));
  } catch (e) { /* ignore */ }
  return true;
}

// 存档合法性（SaveConvert.requireMhgu 的等价；此模块避免循环依赖，用同值判断）
const MARK_OFFSET: number = 0x14;
const MARK: number[] = [0x74, 0xee, 0xb2, 0x36];

function requireMhguSave(data: Uint8Array): void {
  if (data.byteLength !== SIZE_MHGU) {
    throw new Error('存档大小不正确（bytes）：MHGU 存档 需要 ' + SIZE_MHGU + ' 字节。');
  }
  for (let i: number = 0; i < MARK.length; i++) {
    if (data[MARK_OFFSET + i] !== MARK[i]) {
      throw new Error('存档标记不正确（marker）：偏移 0x14 处不是 74 ee b2 36，这不是 MHGU 存档。');
    }
  }
}
