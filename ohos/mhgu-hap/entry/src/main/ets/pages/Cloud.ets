// 云存档面板 —— 与安卓 CloudActivity + CloudCore 全面对齐：
// 双列菜单 / 备份与上传 / 使用说明 / 连接设置 / 云端列表 / 条目详情（下载并覆盖 / 仅下载）/
// 本地存档列表与详情（删除确认 / 覆盖确认）/ 校验并暂存（confirm）/ 已暂存（staged）/
// 云存档恢复（recover，含 failed 记录）/ 离开守卫（leave）/ 重启并应用（restartApp）。
// 恢复不再直接写活存档：全部走 CloudCore.stage → 下次启动 applyPending（先备份再替换）。
import { router } from '@kit.ArkUI';
import mhgu from 'libmhgu.so';
import { common, Want } from '@kit.AbilityKit';
import { preferences } from '@kit.ArkData';
import { fileIo as fs } from '@kit.CoreFileKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { BusinessError } from '@kit.BasicServicesKit';
import { CancelFlag, DavItem, WebDavClient } from '../common/WebDav';
import { isMhxx, toSwitch, SIZE_MHGU, SIZE_MHXX } from '../common/SaveConvert';
import { encryptSecret, decryptSecretEx, DecryptResult } from '../common/SecureStore';
import { SaveArchive, ZipFormatError, snapshotName } from '../common/CloudArchive';
import { hasPending, latestFailureNote, stage } from '../common/CloudCore';

const PREF_STORE: string = 'relink-cloud';
const K_EMAIL: string = 'user';
const K_PASSWORD: string = 'app_password';
class CloudParams {
  system: string = '';
  saveDir: string = '';   // 实际存档目录（Index.ets 的 saveDirFor：真实大小写），安卓 CloudLayout 同语义
}

// 存档结构校验（对齐安卓 CloudFiles.check）：版本号 198 + 3 个角色槽标记(bit0 置 0) + 分区表。
// MHGU 从偏移 36 开始；MHXX(3DS) 从 0 开始，分区表数值不同。
const GU_LAYOUT: number[] = [28, 0xb281, 0x18cc78, 0x2ac53c, 0x3cbe00];
const XX_LAYOUT: number[] = [28, 0xb280, 0x126474, 0x244c34, 0x3633f4];

function checkSave(bytes: Uint8Array, xx: boolean): string {
  const want: number = xx ? SIZE_MHXX : SIZE_MHGU;
  if (bytes.length !== want) return '存档大小不对（' + bytes.length + ' 字节）';
  // 安卓 SaveConverter.requireMhgu 的标记校验：偏移 0x14 必须是 74 ee b2 36（MHGU 存档签名）
  if (!xx && (bytes[0x14] !== 0x74 || bytes[0x15] !== 0xee || bytes[0x16] !== 0xb2 || bytes[0x17] !== 0x36)) {
    return '存档标记不正确（marker）：偏移 0x14 处不是 74 ee b2 36';
  }
  const dv: DataView = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const base: number = xx ? 0 : 36;
  const layout: number[] = xx ? XX_LAYOUT : GU_LAYOUT;
  if (dv.getInt32(base, true) !== 198) return '不支持此存档版本';
  for (let i: number = 0; i < 3; i++) {
    if ((bytes[base + 4 + i] & 0xfe) !== 0) return '角色槽标记错误';
  }
  for (let i: number = 0; i < layout.length; i++) {
    if (dv.getInt32(base + 8 + i * 4, true) !== layout[i]) return '存档分区表错误';
  }
  return '';  // 空串 = 通过
}

// 安卓 CloudFiles.snapshot 的本地快照名：<label>_<yyyyMMdd_HHmmss>_<8位随机>.zip
function snapshotFile(label: string): string {
  const d: Date = new Date();
  const p: (n: number) => string = (n: number): string => n.toString().padStart(2, '0');
  const stamp: string = '' + d.getFullYear() + p(d.getMonth() + 1) + p(d.getDate()) + '_'
    + p(d.getHours()) + p(d.getMinutes()) + p(d.getSeconds());
  let rand: string = '';
  for (let i: number = 0; i < 8; i++) {
    rand += '0123456789abcdef'.charAt(Math.floor(Math.random() * 16));
  }
  return label + '_' + stamp + '_' + rand + '.zip';
}

function displayDate(raw: string): string {
  if (raw.length === 0) return '日期未知';
  const d: Date = new Date(raw);
  if (isNaN(d.getTime())) return raw;
  return d.getFullYear() + '-' + (d.getMonth() + 1).toString().padStart(2, '0')
    + '-' + d.getDate().toString().padStart(2, '0') + ' '
    + d.getHours().toString().padStart(2, '0') + ':' + d.getMinutes().toString().padStart(2, '0');
}

function fileDate(mtime: number): string {
  const d: Date = new Date(mtime * 1000);
  return d.getFullYear() + '-' + (d.getMonth() + 1).toString().padStart(2, '0')
    + '-' + d.getDate().toString().padStart(2, '0') + ' '
    + d.getHours().toString().padStart(2, '0') + ':' + d.getMinutes().toString().padStart(2, '0');
}

function errText(e: Object | string | number | undefined): string {
  if (e === undefined) return '未知错误';
  if (typeof e === 'string') return e;
  if (typeof e === 'number') return String(e);
  const o: Record<string, Object> = e as Record<string, Object>;
  const m: Object | undefined = o['message'];
  return m === undefined ? String(e) : String(m);
}

// 本地存档列表条目（安卓 local 列表：名字 + 修改日期，按 mtime 倒序）
class LocalEntry {
  name: string = '';
  date: string = '';
  mtime: number = 0;
}

@Entry
@Component
struct Cloud {
  @State private page: string = 'menu';
  @State private status: string = '';
  @State private busy: boolean = false;
  @State private email: string = '';
  @State private password: string = '';
  @State private items: DavItem[] = [];
  @State private localItems: LocalEntry[] = [];
  @State private folder: string = 'MHGU';
  // 暂存状态（安卓 menu 里「云存档恢复」的动态副标题 + recover 页内容）
  @State private pendingFlag: boolean = false;
  @State private pendingNote: string = '';
  @State private cloudCount: number = 0;

  private ctx: common.UIAbilityContext | null = null;
  private systemPath: string = '';
  private savePath: string = '';   // 实际存档目录（save_0 的父目录）
  private homeDir: string = '';
  private archiveDir: string = '';
  private store: preferences.Preferences | null = null;
  private cancel: CancelFlag | null = null;
  private currentItem: DavItem | null = null;
  private pwdProblem: string = '';  // 密码读不出来的原因（HUKS 密钥失效等），空表示没问题
  private currentLocal: string = '';
  // 确认屏的动作与返回目标（安卓 confirm(name,parent,action)）
  private confirmName: string = '';
  private confirmRun: (() => void) | null = null;
  private confirmBack: string = 'localItem';
  private guideParent: string = 'menu';

  async aboutToAppear(): Promise<void> {
    const p: CloudParams = router.getParams() as CloudParams;
    this.systemPath = p && typeof p.system === 'string' ? p.system : '';
    if (p && typeof p.saveDir === 'string' && p.saveDir.length > 0) this.savePath = p.saveDir;
    const c: common.UIAbilityContext = this.getUIContext().getHostContext() as common.UIAbilityContext;
    this.ctx = c;
    const nativeHome: string = mhgu.getEnv('MHGU_HOME');
    this.homeDir = nativeHome.length > 0 ? nativeHome : c.filesDir + '/home';
    this.archiveDir = this.homeDir + '/MHGUCloud/archives';
    try {
      try { fs.accessSync(this.archiveDir); } catch (e0) { fs.mkdirSync(this.archiveDir, true); }
      // 目录已存在（第二次进云面板）时 mkdirSync 有的版本仍抛 "File exists"：预检后只在缺失时建。
      this.store = preferences.getPreferencesSync(c, { name: PREF_STORE });
      this.email = String(this.store.getSync(K_EMAIL, ''));
      const storedPw: string = String(this.store.getSync(K_PASSWORD, ''));
      if (storedPw.length > 0) {
        const dec: DecryptResult = await decryptSecretEx(storedPw);
        if (dec.ok) {
          this.password = dec.value;
          this.pwdProblem = '';
        } else {
          this.pwdProblem = '保存的应用密码读不出来（' + dec.reason + '），请重新输入一次';
          this.password = '';
        }
      } else {
        this.password = '';
      }
    } catch (e) {
      this.status = '读取配置失败：' + errText(e);
      hilog.error(0x0000, 'SEC', 'Cloud init failed: %{public}s', errText(e));
    }
    this.goMenu();
  }

  aboutToDisappear(): void {
    // 安卓 CloudActivity.onPause 调 rememberAccount：玩家输入邮箱/密码后直接返回也要保存
    if (this.email.trim().length > 0 && this.password.trim().length > 0) {
      this.saveCredentials();
    }
    this.cancel = null;
  }

  // 安卓 leave()：有暂存时先提醒，否则直接回游戏
  onBackPress(): boolean {
    if (this.page !== 'menu') { this.navBack(); return true; }
    if (hasPending(this.homeDir)) { this.page = 'leave'; return true; }
    router.back();
    return true;
  }

  private slotDir(): string {
    const base: string = this.savePath.length > 0 ? this.savePath : this.homeDir + '/Saves';
    return base + '/save_0';
  }

  private zipPath(): string {
    return this.slotDir() + '/system';
  }

  private navBack(): void {
    if (this.page === 'guide') {
      this.page = this.guideParent === 'settings' ? 'settings' : 'menu';
      return;
    }
    if (this.page === 'confirmDelete' || this.page === 'confirmRestore') {
      this.page = this.confirmBack;
      return;
    }
    if (this.page === 'item') { this.page = 'cloud'; return; }
    if (this.page === 'localItem') { this.page = 'local'; return; }
    this.goMenu();
  }

  // ---------------- 每次操作前把凭据写回（安卓 rememberAccount；空字段绝不抹掉已存账号） ----------------
  private async rememberAccount(): Promise<void> {
    if (!this.store) return;
    const user: string = this.email.trim();
    const pw: string = this.password.trim();
    if (user.length === 0 || pw.length === 0) return;
    try {
      this.store.putSync(K_EMAIL, user);
      const sealed: string = await encryptSecret(pw);
      this.store.putSync(K_PASSWORD, sealed);
      await this.store.flush();
    } catch (e) { /* 写不进去不影响本次操作 */ }
  }

  // task：busy 门控 + 状态文案 + 异常堆栈落盘（安卓 run(job,done) 的对应物）。
  // job 返回成功文案；返回空串则显示「<label>完成」。
  private async task(label: string, job: (flag: CancelFlag) => Promise<string>): Promise<void> {
    if (this.busy) return;
    const flag: CancelFlag = new CancelFlag();
    this.cancel = flag;
    this.busy = true;
    this.status = label + '…';
    await this.rememberAccount();
    try {
      const done: string = await job(flag);
      if (!flag.cancelled) this.status = done.length > 0 ? done : label + '完成';
    } catch (e) {
      this.status = '操作失败 · ' + errText(e);
    } finally {
      this.busy = false;
      this.cancel = null;
    }
  }

  private async saveCredentials(): Promise<void> {
    try {
      if (!this.store) return;
      this.store.putSync(K_EMAIL, this.email.trim());
      const pw: string = this.password.trim();
      const sealed: string = await encryptSecret(pw);
      this.store.putSync(K_PASSWORD, sealed);
      await this.store.flush();
      this.status = '已保存';
      if (this.pwdProblem.length > 0) {
        // 重新保存成功后清掉旧警告
        this.pwdProblem = '';
      }
    } catch (e) {
      this.status = '保存失败：' + errText(e);
    }
  }

  private client(): WebDavClient {
    if (this.email.length === 0 || this.password.length === 0) {
      throw new Error('请先在连接设置填写邮箱和应用密码');
    }
    return new WebDavClient(this.email, this.password);
  }

  // ---------------- 当前存档读取（安卓 CloudFiles.current：保存中拒绝 + 完整校验） ----------------
  private currentSave(): Uint8Array {
    const slot: string = this.slotDir();
    const guards: string[] = ['system.mhgu-tmp', 'system.mhgu-commit', 'system_backup.mhgu-tmp', 'system_backup.mhgu-commit'];
    for (let i: number = 0; i < guards.length; i++) {
      if (fs.accessSync(slot + '/' + guards[i])) throw new Error('游戏正在保存，请稍后重试');
    }
    const data: Uint8Array = this.readWhole(this.zipPath());
    const problem: string = checkSave(data, false);
    if (problem.length > 0) throw new Error('当前存档校验未通过：' + problem);
    return data;
  }

  private testConnection(): void {
    const email: string = this.email.trim();
    const password: string = this.password.trim();
    if (email.length === 0 || password.length === 0) {
      this.status = '请填写邮箱和应用密码';
      return;
    }
    this.saveCredentials();
    const client: WebDavClient = new WebDavClient(email, password);
    this.task('连接测试', async (flag: CancelFlag): Promise<string> => {
      await client.test(flag);
      return this.email.trim().startsWith('gdrive:') ? 'Google Drive 连接成功' : '坚果云连接成功';
    });
  }

  private goMenu(): void {
    this.pendingFlag = hasPending(this.homeDir);
    const note: string | null = latestFailureNote(this.homeDir);
    this.pendingNote = note === null ? '' : note;
    this.page = 'menu';
    this.status = '';
  }

  private recoverSubtitle(): string {
    if (this.pendingFlag) return '已暂存 · 重启后应用';
    if (this.pendingNote.length > 0) return '上次恢复被拒绝 · 查看记录';
    return '下载暂存与恢复记录';
  }

  // ---------------- 云端列表 ----------------
  private openList(folder: string): void {
    if (this.email.length === 0 || this.password.length === 0) {
      this.page = 'settings';
      this.status = '请先在连接设置填写邮箱和应用密码';
      return;
    }
    this.folder = folder;
    this.items = [];
    this.cloudCount = 0;
    this.page = 'cloud';
    this.refresh();
  }

  private refresh(): void {
    let client: WebDavClient;
    const folder: string = this.folder;
    try { client = this.client(); } catch (e) { this.status = errText(e); return; }
    this.task('正在读取云存档', async (flag: CancelFlag): Promise<string> => {
      this.items = await client.list(folder, flag);
      this.cloudCount = this.items.length;
      return '/MH存档/' + folder + '     ·     共 ' + this.items.length + ' 个存档';
    });
  }

  // ---------------- 备份与上传（安卓 backup(upload)：snapshot(MHGU) + 可选 dav.upload） ----------------
  private backupLocal(): void {
    this.task('备份到本地', async (_flag: CancelFlag): Promise<string> => {
      const data: Uint8Array = this.currentSave();
      const zip: SaveArchive = await SaveArchive.fromBytes(data);
      const name: string = snapshotFile('MHGU');
      this.writeFile(this.archiveDir + '/' + name, zip.bytes);
      this.localItems = this.listLocal();
      return '已备份到本地';
    });
  }

  private upload(): void {
    let client: WebDavClient;
    try { client = this.client(); } catch (e) { this.status = errText(e); return; }
    this.task('备份并上传', async (flag: CancelFlag): Promise<string> => {
      const data: Uint8Array = this.currentSave();
      const zip: SaveArchive = await SaveArchive.fromBytes(data);
      const name: string = snapshotName();
      // 安卓 CloudActivity.backup：先把快照落盘到 archives 并校验，再上传这个文件（失败要报错，不能假称已备份）
      this.writeFile(this.archiveDir + '/' + snapshotFile('MHGU'), zip.bytes);
      this.localItems = this.listLocal();
      await client.upload('MHGU', name, zip.bytes, flag);
      return '已备份、上传并回读校验';
    });
  }

  // ---------------- 下载（安卓 CloudCore.download / CloudFiles.download） ----------------
  private downloadCloud(item: DavItem, apply: boolean): void {
    const folder: string = this.folder;
    let client: WebDavClient;
    try { client = this.client(); } catch (e) { this.status = errText(e); return; }
    this.task(apply ? '下载并覆盖' : '仅下载', async (flag: CancelFlag): Promise<string> => {
      const raw: Uint8Array = new Uint8Array((await client.download(folder, item.name, flag)).body);
      let save: Uint8Array;
      if (SaveArchive.hasDeflateEntry(raw)) {
        const tmpDir: string = getContext(this).cacheDir + '/cloud-dl';
        try { fs.accessSync(tmpDir); } catch (e2) { fs.mkdirSync(tmpDir, true); }
        save = await SaveArchive.extractSystemViaKit(raw, tmpDir);
      } else {
        save = SaveArchive.parse(raw, 'system');
      }
      const xx: boolean = isMhxx(save);
      const problem: string = checkSave(save, xx);
      if (problem.length > 0) throw new Error('云端存档未通过校验：' + problem);
      if (xx) {
        // MHXX(3DS)：用当前 MHGU 存档当模板转换（安卓 CloudCore.download 同序）
        let template: Uint8Array;
        try { template = this.currentSave(); } catch (e0) {
          throw new Error('下载 MHXX 存档需要当前有效的 MHGU 存档作为模板（template）。');
        }
        save = toSwitch(save, template);
        const problem2: string = checkSave(save, false);
        if (problem2.length > 0) throw new Error('MHXX 转换后未通过校验：' + problem2);
      }
      // 与安卓一致：下载的存档都在本地 archives 留一份 from_<folder>_*
      try {
        this.writeFile(this.archiveDir + '/' + snapshotFile('from_' + folder), SaveArchive.fromBytes(save).bytes);
        this.localItems = this.listLocal();
      } catch (e0) { /* 留档失败不挡主流程 */ }
      if (apply) {
        // 暂存，绝不在这里碰活存档：重启时先备份再替换（安卓 CloudCore.download → stage）
        stage(this.homeDir, this.slotDir(), save);
        this.page = 'staged';
        return '';
      }
      this.page = 'local';
      this.status = '下载与校验完成，未改动游戏存档';
      return '';
    });
  }

  // ---------------- 本地存档 ----------------
  private listLocal(): LocalEntry[] {
    const out: LocalEntry[] = [];
    try {
      const all: string[] = fs.listFileSync(this.archiveDir);
      for (let i: number = 0; i < all.length; i++) {
        if (!all[i].toLowerCase().endsWith('.zip')) continue;
        const e: LocalEntry = new LocalEntry();
        e.name = all[i];
        try {
          const st: fs.Stat = fs.statSync(this.archiveDir + '/' + all[i]);
          e.mtime = st.mtime;
          e.date = fileDate(st.mtime);
        } catch (e0) { e.date = ''; }
        out.push(e);
      }
    } catch (e) { /* 目录不存在 */ }
    out.sort((a: LocalEntry, b: LocalEntry): number => b.mtime - a.mtime);
    return out;
  }

  private openLocal(): void {
    this.localItems = this.listLocal();
    this.page = 'local';
    this.status = '共 ' + this.localItems.length + ' 个本地存档';
  }

  // 安卓 stageLocal：extract → 判定 xx → check(xx) → toSwitch(模板) → check(false) → CloudCore.stage
  private stageLocalFile(file: string): void {
    this.task('覆盖本地存档', async (_flag: CancelFlag): Promise<string> => {
      const raw: Uint8Array = this.readWhole(file);
      let save: Uint8Array = SaveArchive.parse(raw, 'system');
      const xx: boolean = isMhxx(save);
      const problem: string = checkSave(save, xx);
      if (problem.length > 0) throw new Error('存档未通过校验：' + problem);
      if (xx) {
        let template: Uint8Array;
        try { template = this.currentSave(); } catch (e0) {
          throw new Error('MHXX 存档需要当前有效的 MHGU 存档作为模板（template）。');
        }
        save = toSwitch(save, template);
        const problem2: string = checkSave(save, false);
        if (problem2.length > 0) throw new Error('MHXX 转换后未通过校验：' + problem2);
      }
      stage(this.homeDir, this.slotDir(), save);
      this.page = 'staged';
      return '';
    });
  }

  private deleteLocal(name: string): void {
    try {
      fs.unlinkSync(this.archiveDir + '/' + name);
      this.localItems = this.listLocal();
      this.page = 'local';
      this.status = '已删除本地 ZIP';
    } catch (e) {
      this.status = '删除失败：' + errText(e);
    }
  }

  // ---------------- 暂存应用（安卓 restartApp：重启应用，下次启动 applyPending） ----------------
  private restartAndApply(): void {
    if (!hasPending(this.homeDir)) { this.status = '没有等待应用的云存档'; return; }
    const c = this.ctx;
    if (c === null) return;
    try {
      const want: Want = { bundleName: c.abilityInfo.bundleName, abilityName: c.abilityInfo.name };
      c.restartApp(want).then(() => { /* 重启中 */ }).catch((e: Object) => {
        this.status = '重启失败，请手动关闭并重新打开应用以应用存档';
      });
    } catch (e) {
      this.status = '无法自动重启，请手动关闭并重新打开应用以应用存档';
    }
  }

  // ---------------- 文件工具 ----------------
  private readWhole(path: string): Uint8Array {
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

  // 原子写：先写 <path>.part，校验长度，再改名覆盖（安卓 CloudFiles.commit 语义）
  private writeFile(path: string, bytes: Uint8Array): void {
    const part: string = path + '.part';
    const f: fs.File = fs.openSync(part, fs.OpenMode.CREATE | fs.OpenMode.WRITE_ONLY | fs.OpenMode.TRUNC);
    let wrote: number = 0;
    try {
      let off: number = 0;
      while (off < bytes.length) {
        // 同上：fs.writeSync 的 offset 是文件写入位置，数据总从 buffer 开头取 —— 每轮切独立 chunk。
        const chunkLen: number = Math.min(1 << 20, bytes.length - off);
        const chunk: ArrayBuffer = bytes.buffer.slice(bytes.byteOffset + off, bytes.byteOffset + off + chunkLen);
        const n: number = fs.writeSync(f.fd, chunk, { offset: off, length: chunkLen });
        if (n <= 0) throw new Error('写入存档失败（磁盘空间不足？）');
        off += n;
        wrote = off;
      }
    } catch (e) {
      try { fs.closeSync(f.fd); } catch (e2) { /* ignore */ }
      try { fs.unlinkSync(part); } catch (e3) { /* ignore */ }
      throw e as Error;
    }
    fs.closeSync(f.fd);
    if (wrote !== bytes.length) throw new Error('写入不完整（' + wrote + '/' + bytes.length + '）');
    try { fs.unlinkSync(path); } catch (e) { /* 原文件可能不存在 */ }
    fs.renameSync(part, path);
  }

  // ---------------- UI ----------------
  private title(): string {
    if (this.page === 'menu') return 'MHGU CLOUD';
    if (this.page === 'cloud') return this.folder + ' 云存档     ·     ' + this.cloudCount + ' 个';
    if (this.page === 'local') return '本地存档';
    if (this.page === 'settings') return '连接设置';
    if (this.page === 'backup') return '备份与上传';
    if (this.page === 'guide') return '首次配置云存档';
    if (this.page === 'confirmRestore') return '确认恢复存档';
    if (this.page === 'confirmDelete') return '确认删除';
    if (this.page === 'staged') return '云存档已暂存';
    if (this.page === 'recover') return '云存档恢复';
    if (this.page === 'leave') return '有暂存的云存档';
    return this.page === 'item' ? (this.currentItem ? this.currentItem.name : '存档详情')
      : (this.currentLocal.length > 0 ? this.currentLocal : '存档详情');
  }

  @Builder
  Heading(t: string) {
    Text(t).fontSize(15).fontWeight(FontWeight.Bold).fontColor('#8FA79B')
      .width('100%').padding({ left: 4, top: 2, bottom: 0 })
  }

  @Builder
  Prose(text: string) {
    Text(text).fontSize(14).fontColor('#C8D6CB').lineHeight(23)
      .width('100%').padding({ left: 6, right: 6, top: 6, bottom: 10 })
  }

  @Builder
  Action(title: string, subtitle: string, action: () => void) {
    Row() {
      Column({ space: 3 }) {
        Text(title).fontSize(17).fontColor('#F2EED8').maxLines(2).textOverflow({ overflow: TextOverflow.Ellipsis })
        if (subtitle.length > 0) {
          Text(subtitle).fontSize(11).fontColor('#A8B8AF').maxLines(2).textOverflow({ overflow: TextOverflow.Ellipsis })
        }
      }
      .alignItems(HorizontalAlign.Start)
      .layoutWeight(1)
      Text('›').fontSize(22).fontColor('#DEB243')
    }
    .width('100%')
    .padding({ left: 18, right: 18, top: 13, bottom: 13 })
    .backgroundColor('#18231F')
    .borderRadius(8)
    .margin({ bottom: 8 })
    .onClick(() => { if (!this.busy) action(); })
  }

  @Builder
  Content() {
    Column({ space: 8 }) {
      if (this.page === 'menu') {
        // 安卓 menu：左列 63%「选择云存档来源」，右列 37%「存档操作」
        Row({ space: 10 }) {
          Column({ space: 8 }) {
            this.Heading('选择云存档来源')
            this.Action('MHGU', '/MH存档/MHGU', (): void => { this.openList('MHGU'); })
            this.Action('MHXX', '/MH存档/MHXX', (): void => { this.openList('MHXX'); })
            this.Action('本地存档', '下载与备份', (): void => { this.openLocal(); })
            this.Action('云存档恢复', this.recoverSubtitle(), (): void => { this.page = 'recover'; })
          }.layoutWeight(63).alignItems(HorizontalAlign.Start)
          Column({ space: 8 }) {
            this.Heading('存档操作')
            this.Action('备份与上传', this.email.trim().startsWith('gdrive:') ? '上传至 Google Drive' : '上传至坚果云端', (): void => { this.page = 'backup'; })
            this.Action('连接设置', this.email.length === 0 ? '点击配置' : this.email, (): void => { this.page = 'settings'; })
            this.Action('使用说明', '', (): void => { this.guideParent = 'menu'; this.page = 'guide'; })
            this.Action('返回游戏', '', (): void => { this.onBackPress(); })
          }.layoutWeight(37).alignItems(HorizontalAlign.Start)
        }.width('100%').alignItems(VerticalAlign.Top)
      } else if (this.page === 'backup') {
        this.Action('备份到本地', '在本机留一份 ZIP（MHGUCloud/archives）', (): void => { this.backupLocal(); })
        this.Action('备份并上传', this.email.trim().startsWith('gdrive:') ? '上传至 Google Drive' : '上传至坚果云端', (): void => { this.upload(); })
      } else if (this.page === 'guide') {
        this.Prose('【坚果云 JianguoYun】\n'
          + '1   登录坚果云网页版，打开账户信息 → 安全选项 → 第三方应用管理，添加 MHGU CLOUD 并生成应用密码。\n\n'
          + '【Google Drive（谷歌网盘）】\n'
          + '2   在连接设置切换至 Google Drive：标识填写 gdrive:<ClientID>[:<Secret>]（配合 Refresh Token）或 gdrive:token（配合临时 Access Token），并在令牌栏粘贴对应令牌。\n\n'
          + '【通用说明】\n'
          + '3   上传至 /MH存档/MHGU。从 /MH存档/MHXX 下载会使用当前 MHGU 存档转换。\n\n'
          + '4   请先在本机建立存档。下载会先校验并暂存到 MHGUCloud/pending，当前存档不会改动；回到标题界面后选择“重启并应用”。重启时会先自动备份当前存档到 MHGUCloud/backups，再替换三个角色槽（system 与 system_backup）。若下载后游戏又保存过，恢复会被拒绝，以保护最新进度。\n\n'
          + '5   本地归档保存在 MHGUCloud/archives，备份到本地、仅下载和备份并上传都会在这里留下 ZIP。')
        this.Action('连接设置', '', (): void => { this.guideParent = 'settings'; this.page = 'settings'; })
        this.Action('返回', '', (): void => { this.navBack(); })
      } else if (this.page === 'settings') {
        this.Action(
          '云盘服务',
          this.email.trim().startsWith('gdrive:')
            ? 'Google Drive（点击切换为坚果云）'
            : '坚果云 JianguoYun（点击切换为 Google Drive）',
          (): void => {
            if (this.email.trim().startsWith('gdrive:')) {
              this.email = '';
              this.password = '';
            } else {
              this.email = 'gdrive:token';
              this.password = '';
            }
          }
        )
        Text(this.email.trim().startsWith('gdrive:') ? 'Google Drive 标识（gdrive:...）' : '邮箱').fontSize(13).fontColor('#A8B8AF')
        TextInput({
          text: this.email,
          placeholder: this.email.trim().startsWith('gdrive:') ? 'gdrive:<ClientID>[:<Secret>] 或 gdrive:token' : '坚果云登录邮箱'
        })
          .placeholderColor('#A8B8AF').caretColor('#DEB243')
          .width('100%').height(42).backgroundColor('#18231F').fontColor('#F2EED8')
          .onChange((v: string) => { this.email = v; })
        Text(this.email.trim().startsWith('gdrive:') ? 'OAuth Token（可见）' : '应用密码（可见，不是登录密码）').fontSize(13).fontColor('#A8B8AF')
        TextInput({
          text: this.password,
          placeholder: this.email.trim().startsWith('gdrive:') ? 'Refresh Token 或 Access Token' : '坚果云第三方应用密码'
        })
          .placeholderColor('#A8B8AF').caretColor('#DEB243')
          .width('100%').height(42).backgroundColor('#18231F').fontColor('#F2EED8')
          .onChange((v: string) => { this.password = v; })
        Row({ space: 10 }) {
          Button('保存').layoutWeight(1).enabled(!this.busy).onClick(() => { this.saveCredentials(); })
          Button('测试连接').layoutWeight(1).enabled(!this.busy).onClick(() => { this.testConnection(); })
        }.width('100%').margin({ top: 8 })
        this.Action('配置教程', '', (): void => { this.guideParent = 'settings'; this.page = 'guide'; })
        this.Action('保存并返回', '', async (): Promise<void> => {
          await this.saveCredentials();
          this.goMenu();
        })
      } else if (this.page === 'cloud') {
        if (this.items.length === 0) {
          Text(this.busy ? '正在读取云端列表…' : '当前列表为空').fontSize(14).fontColor('#A8B8AF')
        }
        ForEach(this.items, (item: DavItem) => {
          this.Action(item.name, '上传日期：' + displayDate(item.modified), (): void => {
            this.currentItem = item;
            this.page = 'item';
          })
        }, (item: DavItem) => item.name)
        this.Action('刷新', '', (): void => { this.refresh(); })
      } else if (this.page === 'item') {
        Text((this.currentItem ? this.currentItem.name : '') + '\n上传日期：'
          + (this.currentItem ? displayDate(this.currentItem.modified) : ''))
          .fontSize(13).fontColor('#A8B8AF')
        this.Action('下载并覆盖', this.folder === 'MHXX' ? '转换为 MHGU 后暂存，重启后替换' : '先校验并暂存，重启后替换三个角色槽',
          (): void => { if (this.currentItem) this.downloadCloud(this.currentItem, true); })
        this.Action('仅下载', '保存在本地存档，不覆盖游戏进度', (): void => {
          if (this.currentItem) this.downloadCloud(this.currentItem, false);
        })
        this.Action('返回', '', (): void => { this.page = 'cloud'; })
      } else if (this.page === 'local') {
        if (this.localItems.length === 0) {
          Text('尚无已下载或备份的存档').fontSize(14).fontColor('#A8B8AF')
          this.Action('备份到本地', '', (): void => { this.backupLocal(); })
        }
        ForEach(this.localItems, (e: LocalEntry) => {
          this.Action(e.name, e.date, (): void => { this.currentLocal = e.name; this.page = 'localItem'; })
        }, (e: LocalEntry) => e.name)
        if (this.localItems.length > 0) {
          this.Action('备份到本地', '', (): void => { this.backupLocal(); })
        }
      } else if (this.page === 'localItem') {
        this.Action('删除存档', '只删除此本地 ZIP', (): void => {
          this.confirmName = this.currentLocal;
          this.confirmBack = 'localItem';
          this.confirmRun = (): void => { this.deleteLocal(this.currentLocal); };
          this.page = 'confirmDelete';
        })
        this.Action('覆盖本地存档', '先校验并暂存，重启后替换三个角色槽', (): void => {
          const name: string = this.currentLocal;
          this.confirmName = name;
          this.confirmBack = 'localItem';
          this.confirmRun = (): void => { this.stageLocalFile(this.archiveDir + '/' + name); };
          this.page = 'confirmRestore';
        })
        this.Action('返回', '', (): void => { this.page = 'local'; })
      } else if (this.page === 'confirmRestore') {
        this.Prose('三个角色槽会在应用时整体替换。\n'
          + '存档会先校验并暂存，当前存档不会改动；重启应用时自动备份当前存档到 MHGUCloud/backups，再写入 system 和 system_backup。\n'
          + '如果暂存之后游戏又保存过，恢复会被拒绝，以保护最新进度。\n\n' + this.confirmName)
        this.Action('返回', '', (): void => { this.page = this.confirmBack; })
        this.Action('校验并暂存', '', (): void => { if (this.confirmRun) this.confirmRun(); })
      } else if (this.page === 'confirmDelete') {
        this.Prose(this.confirmName)
        this.Action('返回', '', (): void => { this.page = this.confirmBack; })
        this.Action('确认删除', '', (): void => { if (this.confirmRun) this.confirmRun(); })
      } else if (this.page === 'staged') {
        this.Prose('存档已校验并暂存，当前游戏存档尚未改动。\n\n'
          + '重启会关闭当前游戏（未保存的进度不会保留）。请先回到标题界面，再选择“重启并应用”：重启时会先自动备份当前存档到 MHGUCloud/backups，然后替换 system 和 system_backup。\n\n'
          + '如果暂存之后游戏又保存过，恢复会被拒绝，以保护最新进度；拒绝原因会记录在“云存档恢复”页面。')
        this.Action('重启并应用', '', (): void => { this.restartAndApply(); })
        this.Action('返回云菜单', '', (): void => { this.goMenu(); })
      } else if (this.page === 'recover') {
        if (this.pendingFlag) {
          this.Prose('有一个已下载的云存档等待应用，当前存档尚未改动。\n\n'
            + '选择“重启并应用”：重启会关闭当前游戏（未保存的进度不会保留），先把当前存档备份到 MHGUCloud/backups，再替换 system 和 system_backup。若暂存之后游戏又保存过，恢复会被拒绝，以保护最新进度。')
          this.Action('重启并应用', '', (): void => { this.restartAndApply(); })
        } else {
          this.Prose('没有等待应用的云存档。\n\n从云端选择“下载并覆盖”，或覆盖本地存档时，存档会先校验并暂存到这里，重启应用后生效。')
        }
        if (this.pendingNote.length > 0) {
          this.Prose('上一次暂存恢复未执行（为保护当前存档）：\n' + this.pendingNote
            + '\n\n记录保存在 MHGUCloud/pending 的 failed-*.txt，可手动删除。')
        }
        this.Action('返回', '', (): void => { this.goMenu(); })
      } else if (this.page === 'leave') {
        this.Prose('还有一个已下载的云存档没有应用。现在返回游戏不会替换存档；如果之后游戏又保存过，下次启动时恢复会被拒绝。\n\n'
          + '建议先选择“重启并应用”，重启会关闭当前游戏（未保存的进度不会保留）。')
        this.Action('重启并应用', '', (): void => { this.restartAndApply(); })
        this.Action('仍然返回游戏', '', (): void => { router.back(); })
        this.Action('返回云菜单', '', (): void => { this.goMenu(); })
      }

      // 密码读不出来（HUKS 密钥失效）时必须显眼提示，否则玩家会以为"本来就该再填一次"
      if (this.pwdProblem.length > 0) {
        Text('⚠ ' + this.pwdProblem).fontSize(12).fontColor('#FF9678')
          .width('100%').padding(10).backgroundColor('#1E1210').borderRadius(6)
      }
      if (this.status.length > 0) {
        Text(this.status).fontSize(12).fontColor(this.busy ? '#DEB243' : '#9AC7AC')
          .width('100%').padding(10).backgroundColor('#101714').borderRadius(6)
      }
    }
    .width('100%')
  }

  build() {
    Column() {
      // 头部（安卓 head：标题 + 副标题 + 关闭/返回）
      Row() {
        Column({ space: 2 }) {
          Text(this.page === 'menu' ? 'MHGU CLOUD' : this.title())
            .fontSize(22).fontWeight(FontWeight.Bold).fontColor('#DEB243')
          Text('OHOS · MHRelink 3.1.0 · MulanPSL-2.0').fontSize(10).fontColor('#8FA79B')
        }.alignItems(HorizontalAlign.Start).layoutWeight(1)
        Button(this.page === 'menu' ? '关闭' : '返回').fontSize(12).height(32)
          .backgroundColor('#18231F').fontColor('#F2EED8')
          .onClick(() => { this.onBackPress(); })
      }.width('100%').padding({ left: 20, right: 20, top: 14, bottom: 12 })
      Divider().color('#D4AD49').strokeWidth(1)
      Scroll() {
        Column() {
          this.Content()
        }
        .width('100%').padding({ left: 20, right: 20, top: 12, bottom: 12 })
      }
      .width('100%').layoutWeight(1).align(Alignment.Top)
      Divider().color('#7C8980').strokeWidth(1)
      // 底部状态（安卓 status + foot 提示）
      Column({ space: 2 }) {
        Text(this.status.length > 0 ? this.status
          : (this.page === 'settings' ? '固定目录  /MH存档/MHGU、/MH存档/MHXX     ·     恢复前自动备份原档' : '轻触选项即可操作'))
          .fontSize(11).fontColor('#9AC7AC').maxLines(2)
      }.width('100%').padding({ left: 20, right: 20, top: 8, bottom: 10 })
    }
    .width('100%').height('100%')
    .backgroundColor('#0A100D')
  }
}
