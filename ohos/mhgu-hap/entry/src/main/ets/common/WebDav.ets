import { http } from '@kit.NetworkKit';
import { socket } from '@kit.NetworkKit';
import { buffer, util } from '@kit.ArkTS';
import { GoogleDriveClient, isGDriveUser } from './GoogleDrive';
const B64H: util.Base64Helper = new util.Base64Helper();

export const DAV_HOST: string = 'dav.jianguoyun.com';
export const DAV_BASE: string = 'https://' + DAV_HOST + '/dav/';
export const DAV_ROOT: string = 'MH存档';


// 下载上限（对齐安卓 CloudFiles.MAX_DOWNLOAD）
const MAX_DOWNLOAD: number = 16 * 1024 * 1024;

export class DavItem {
  name: string = '';
  modified: string = '';
  size: number = 0;
}

export class RawBody {
  code: number = 0;
  headers: string = '';
  body: ArrayBuffer = new ArrayBuffer(0);
}

export class CancelFlag {
  cancelled: boolean = false;
}

const encoder: util.TextEncoder = new util.TextEncoder();
const XML_PROPFIND: string = '<?xml version="1.0" encoding="utf-8"?>'
  + '<d:propfind xmlns:d="DAV:"><d:prop>'
  + '<d:displayname/><d:getcontentlength/><d:getlastmodified/><d:resourcetype/>'
  + '</d:prop></d:propfind>';

function bytesOf(s: string): Uint8Array {
  return encoder.encode(s);
}

function strOf(buf: ArrayBuffer): string {
  return buffer.from(buf).toString('utf-8');
}

function bufferOf(s: string): ArrayBuffer {
  const b: Uint8Array = bytesOf(s);
  return b.buffer.slice(b.byteOffset, b.byteOffset + b.byteLength) as ArrayBuffer;
}

export function basicAuth(user: string, password: string): string {
  return 'Basic ' + new util.Base64Helper().encodeToStringSync(bytesOf(user + ':' + password));
}

export function clipName(name: string): boolean {
  return name.length > 0 && name.length <= 200 && name.indexOf('/') < 0 && name.indexOf('\\') < 0
    && name !== '.' && name !== '..';
}

function encodePath(path: string): string {
  let out: string = '';
  const bytes: Uint8Array = bytesOf(path);
  for (let i: number = 0; i < bytes.length; i++) {
    const b: number = bytes[i];
    if ((b >= 65 && b <= 90) || (b >= 97 && b <= 122) || (b >= 48 && b <= 57)
      || b === 45 || b === 46 || b === 95 || b === 126 || b === 47) {
      out += String.fromCharCode(b);
    } else {
      out += '%' + b.toString(16).toUpperCase().padStart(2, '0');
    }
  }
  return out;
}

export function folderUrl(folder: string): string {
  return DAV_BASE + encodePath(DAV_ROOT + '/' + folder) + '/';
}

export function fileUrl(folder: string, name: string): string {
  return folderUrl(folder) + encodeURIComponent(name);
}

function errorMessage(e: Object | string | number | undefined): string {
  if (e === undefined) return '未知错误';
  if (typeof e === 'string') return e;
  if (typeof e === 'number') return String(e);
  const o: Record<string, Object> = e as Record<string, Object>;
  const msg: Object | undefined = o['message'];
  return msg === undefined ? String(e) : String(msg);
}

function statusText(code: number): string {
  return code === 401 ? '账号或应用密码错误（401）'
    : code === 403 ? '没有权限（403）'
      : code === 404 ? '云端目录不存在（404）'
        : code === 405 ? '服务器拒绝该方法（405）'
          : code === 409 ? '目录冲突（409，可能已存在）'
            : code === 412 ? '云端已有同名文件，未覆盖（412）'
              : code === 423 ? '云端资源被锁定（423）'
                : 'HTTP ' + code;
}

function checkCode(code: number, what: string): void {
  if (code < 200 || code >= 300) throw new Error(what + '失败：' + statusText(code));
}

function makeHeaders(token: string, method: string, path: string, extra: string): string {
  let s: string = method + ' ' + path + ' HTTP/1.1\r\nHost: ' + DAV_HOST + '\r\n'
    + 'Authorization: ' + token + '\r\n'
    + 'User-Agent: MHRelink\r\nAccept-Encoding: identity\r\nConnection: close\r\n';
  if (extra.length > 0) s += extra;
  return s;
}

// @ohos.net.http 的 RequestMethod 没有 PROPFIND/MKCOL，这里用 TLS socket 手写 HTTP/1.1。
function requestTls(token: string, method: string, path: string, extraHeaders: string,
  body: ArrayBuffer | undefined, cancel: CancelFlag | undefined): Promise<RawBody> {
  return new Promise<RawBody>((resolve, reject) => {
    const cli: socket.TLSSocket = socket.constructTLSSocketInstance();
    let raw: ArrayBuffer = new ArrayBuffer(0);
    let done: boolean = false;
    let settled: boolean = false;
    let timer: number = -1;
    let waitStart: number = 0;

    const finish = (err?: Error): void => {
      if (settled) return;
      settled = true;
      if (timer >= 0) clearTimeout(timer);
      cli.off('message');
      cli.off('error');
      cli.off('close');
      cli.close().catch(() => { /* 连接已断开 */ });
      if (err) reject(err); else resolve(parseRaw(raw));
    };
    const onMessage = (info: socket.SocketMessageInfo): void => {
      const part: ArrayBuffer = info.message;
      const merged: Uint8Array = new Uint8Array(raw.byteLength + part.byteLength);
      merged.set(new Uint8Array(raw), 0);
      merged.set(new Uint8Array(part), raw.byteLength);
      raw = merged.buffer as ArrayBuffer;
      waitStart = Date.now();
      if (cancel && cancel.cancelled) finish(new Error('已取消'));
      else if (done && raw.byteLength > 0) finish();
    };
    const onClose = (): void => {
      done = true;
      if (raw.byteLength > 0) finish();
      else if (!settled) finish(new Error('连接被服务器关闭，未收到响应'));
    };
    const onError = (e: Error): void => {
      if (raw.byteLength > 0) return; // 对端提前关闭时 TLS 可能同时报 error，已有完整响应就忽略
      finish(new Error('TLS 错误：' + errorMessage(e)));
    };

    cli.on('message', onMessage);
    cli.on('error', onError);
    cli.on('close', onClose);
    timer = setInterval((): void => {
      if (cancel && cancel.cancelled) { finish(new Error('已取消')); return; }
      if (!settled && Date.now() - waitStart > 15000) finish(new Error('网络请求超时（15 秒）'));
    }, 500);
    waitStart = Date.now();

    // （此前加过显式 bind({0.0.0.0, 0}) 试修 "No bind socket"，实测 connect 反而挂起 15 秒超时——
    //  不 bind，直接 connect。）
    cli.connect({
      address: { address: DAV_HOST, port: 443, family: 1 },
      secureOptions: { ca: undefined },
      ALPNProtocols: ['http/1.1']
    }).then(async (): Promise<void> => {
      if (settled) return;
      if (cancel && cancel.cancelled) { finish(new Error('已取消')); return; }
      const h: string = makeHeaders(token, method, path, extraHeaders);
      await cli.send(bufferOf(h));
      if (body && body.byteLength > 0) await cli.send(body);
    }).catch((e: Error) => {
      if (!settled) finish(new Error('连接云端失败：' + errorMessage(e)));
    });
  });
}

function parseRaw(raw: ArrayBuffer): RawBody {
  const headEnd: number = strOf(raw).indexOf('\r\n\r\n');
  if (headEnd < 0) throw new Error('收到不完整的 HTTP 响应');
  const head: string = strOf(raw.slice(0, headEnd));
  const statusLine: string = head.split(/\r?\n/)[0];
  const m: RegExpExecArray | null = /^HTTP\/\S+\s+(\d{3})/.exec(statusLine);
  const out: RawBody = new RawBody();
  out.code = m ? parseInt(m[1], 10) : 0;
  out.headers = head;
  out.body = raw.slice(headEnd + 4);
  return out;
}

// GET/PUT 用 http 模块原生支持，省掉手工读取 socket 的大 body。
// 全部 WebDAV 请求统一走 @ohos.net.http（netstack）：TLS socket（socket.TLSSocket）在这台设备上
// connect 挂死/报 No bind socket，而 netstack 的 http 工作正常（DSH 同栈长期使用）。
// PROPFIND/MKCOL/DELETE 不是 RequestMethod 枚举值——底层 curl 支持任意 method，字符串传入即可。
async function requestHttp(token: string, method: string, url: string,
  body: ArrayBuffer | undefined, cancel: CancelFlag | undefined, extraHeaders: string = ''): Promise<RawBody> {
  const req: http.HttpRequest = http.createHttp();
  const headers: Record<string, string> = {
    'Authorization': token,
    'User-Agent': 'MHRelink',
    'Accept-Encoding': 'identity'
  };
  if (extraHeaders.indexOf('If-None-Match') >= 0) headers['If-None-Match'] = '*';
  if (method === 'PUT') headers['Content-Type'] = 'application/zip';
  else if (body !== undefined) headers['Content-Type'] = 'application/xml; charset=utf-8';
  // body 必须是独立的完整 ArrayBuffer：传入共享视图（byteOffset≠0 或底层 buffer 更大）时
  // netstack 会报 "getIndex +elementSize > viewSize"。统一复制成干净 buffer。
  let safeBody: ArrayBuffer | undefined = undefined;
  if (body !== undefined) {
    safeBody = new ArrayBuffer(body.byteLength);
    new Uint8Array(safeBody).set(new Uint8Array(body));
  }
  try {
    const methodValue: Object = (http.RequestMethod as Record<string, Object>)[method] !== undefined
      ? (http.RequestMethod as Record<string, Object>)[method]
      : method;  // PROPFIND/MKCOL 等自定义 method：字符串直接传（netstack 底层是 curl）
    const opts: http.HttpRequestOptions = {
      method: methodValue as http.RequestMethod,
      header: headers,
      expectDataType: http.HttpDataType.ARRAY_BUFFER,
      usingCache: false,
      usingProxy: false,
      connectTimeout: 15000,
      readTimeout: 30000,
      body: safeBody
    };
    if (cancel && cancel.cancelled) { req.destroy(); throw new Error('已取消'); }
    const res: http.HttpResponse = await req.request(url, opts);
    const out: RawBody = new RawBody();
    out.code = res.responseCode as number;
    out.headers = String(res.header);
    if (res.result instanceof ArrayBuffer) out.body = res.result as ArrayBuffer;
    return out;
  } catch (e) {
    throw new Error('网络请求失败：' + errorMessage(e));
  } finally {
    req.destroy();
  }
}

function parseXml(resp: RawBody): string {
  checkCode(resp.code, 'WebDAV');
  return strOf(resp.body);
}

function tagBlocks(xml: string): string[] {
  const out: string[] = [];
  const re: RegExp = /<d:response\b[^>]*>([\s\S]*?)<\/d:response>/gi;
  let m: RegExpExecArray | null = re.exec(xml);
  while (m !== null) {
    out.push(m[1]);
    m = re.exec(xml);
  }
  return out;
}

function tagText(block: string, tag: string): string {
  const re: RegExp = new RegExp('<(?:[a-z0-9]+:)?' + tag + '\\b[^>]*>([\\s\\S]*?)</(?:[a-z0-9]+:)?' + tag + '>', 'i');
  const m: RegExpExecArray | null = re.exec(block);
  return m ? m[1].replace(/&amp;/g, '&').replace(/&lt;/g, '<').replace(/&gt;/g, '>').trim() : '';
}

export function parsePropfind(xml: string): DavItem[] {
  const items: DavItem[] = [];
  const blocks: string[] = tagBlocks(xml);
  for (let i: number = 0; i < blocks.length; i++) {
    const block: string = blocks[i];
    const href: string = tagText(block, 'href');
    const parts: string[] = href.split('/');
    let last: string = '';
    for (let j: number = 0; j < parts.length; j++) {
      if (parts[j].length > 0) last = parts[j];
    }
    const name: string = decodeURIComponent(last);
    if (name.length === 0 || href.endsWith('/')) continue; // 目录条目
    if (!clipName(name)) continue;
    const size: number = parseInt(tagText(block, 'getcontentlength'), 10);
    const item: DavItem = new DavItem();
    item.name = name;
    item.modified = tagText(block, 'getlastmodified');
    item.size = isNaN(size) ? 0 : size;
    items.push(item);
  }
  items.sort((a: DavItem, b: DavItem): number => {
    const da: number = Date.parse(a.modified);
    const db: number = Date.parse(b.modified);
    return (isNaN(db) ? 0 : db) - (isNaN(da) ? 0 : da);
  });
  return items;
}

export class WebDavClient {
  private token: string;
  private gdrive: GoogleDriveClient | null = null;

  constructor(user: string, password: string) {
    if (isGDriveUser(user)) {
      this.gdrive = new GoogleDriveClient(user, password);
      this.token = '';
    } else {
      this.token = basicAuth(user, password);
    }
  }

  async test(cancel?: CancelFlag): Promise<void> {
    if (this.gdrive !== null) { await this.gdrive.test(cancel); return; }
    const body: ArrayBuffer = bufferOf(XML_PROPFIND);
    const resp: RawBody = await requestHttp(this.token, 'PROPFIND', DAV_BASE, body, cancel);
    parseXml(resp);
    if (resp.code !== 207 && resp.code !== 200) throw new Error(statusText(resp.code));
  }

  async list(folder: string, cancel?: CancelFlag): Promise<DavItem[]> {
    if (this.gdrive !== null) return await this.gdrive.list(folder, cancel);
    // 只 encode 一次、只拼一次 DAV_BASE（探针实锤：此前 '/dav//dav/' 双拼 + %25 双重编码 → 409）
    const url: string = DAV_BASE + encodePath(DAV_ROOT + '/' + folder) + '/';
    const body: ArrayBuffer = bufferOf(XML_PROPFIND);
    const resp: RawBody = await requestHttp(this.token, 'PROPFIND', url, body, cancel);
    // 云端目录还没建过（从没上传过任何存档）时坚果云对 PROPFIND 回 404/409（父级不存在）：
    // 这是"空列表"的正常状态，不是错误——首次上传会经 ensureFolder 建目录。
    if (resp.code === 404 || resp.code === 409) return [];
    const xml: string = parseXml(resp);
    if (resp.code !== 207 && resp.code !== 200) throw new Error(statusText(resp.code));
    return parsePropfind(xml);
  }

  async mkcol(path: string, cancel?: CancelFlag): Promise<void> {
    const resp: RawBody = await requestHttp(this.token, 'MKCOL', DAV_BASE + encodePath(path) + '/', undefined, cancel);
    // 405 = 已存在，409 = 父目录链上已有同名目录（坚果云对已存在目录返回 409 而不是 405）：
    // 目标就是"目录存在"，这两种都算成功。
    if (resp.code !== 201 && resp.code !== 405 && resp.code !== 409)
      throw new Error('创建目录失败：' + statusText(resp.code));
  }

  async ensureFolder(folder: string, cancel?: CancelFlag): Promise<void> {
    await this.mkcol(DAV_ROOT, cancel);
    await this.mkcol(DAV_ROOT + '/' + folder, cancel);
  }

  async upload(folder: string, name: string, bytes: Uint8Array, cancel?: CancelFlag): Promise<void> {
    if (this.gdrive !== null) { await this.gdrive.upload(folder, name, bytes, cancel); return; }
    if (!clipName(name)) throw new Error('文件名不合法');
    await this.ensureFolder(folder, cancel);
    const buf: ArrayBuffer = bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength) as ArrayBuffer;
    const resp: RawBody = await requestHttp(this.token, 'PUT', fileUrl(folder, name), buf, cancel, 'If-None-Match: *\r\n');
    checkCode(resp.code, '上传');

    const readBack: RawBody = await this.download(folder, name, cancel);
    if (readBack.body.byteLength !== buf.byteLength) {
      throw new Error('上传后回读大小不一致，请刷新确认，不要重复上传');
    }
    const b: Uint8Array = new Uint8Array(readBack.body);
    const a: Uint8Array = new Uint8Array(buf);
    for (let i: number = 0; i < b.length; i++) {
      if (b[i] !== a[i]) throw new Error('上传后回读内容不一致，请刷新确认，不要重复上传');
    }
  }

  async download(folder: string, name: string, cancel?: CancelFlag): Promise<RawBody> {
    if (this.gdrive !== null) return await this.gdrive.download(folder, name, cancel);
    const resp: RawBody = await requestHttp(this.token, 'GET', fileUrl(folder, name), undefined, cancel);
    checkCode(resp.code, '下载');
    if (resp.body.byteLength < 22) throw new Error('下载内容太小，不是有效的 ZIP');
    // 安卓 CloudFiles.MAX_DOWNLOAD = 16 MiB：对端被替换/投毒返回大 body 时不能让它撑爆内存
    if (resp.body.byteLength > MAX_DOWNLOAD) {
      throw new Error('下载内容超过 16 MiB，拒绝处理（云端的存档包不应这么大）');
    }
    return resp;
  }

  async remove(folder: string, name: string, cancel?: CancelFlag): Promise<void> {
    const resp: RawBody = await requestHttp(this.token, 'DELETE',
      DAV_BASE + encodePath(DAV_ROOT + '/' + folder + '/' + name), undefined, cancel);
    if (resp.code !== 200 && resp.code !== 204) throw new Error('删除失败：' + statusText(resp.code));
  }
}
