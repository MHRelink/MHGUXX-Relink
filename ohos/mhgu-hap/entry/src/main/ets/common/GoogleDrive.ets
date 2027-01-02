// SPDX-License-Identifier: MulanPSL-2.0
// Copyright (c) 2026 MEKCCK, MHRelink, and Contributors
import { http } from '@kit.NetworkKit';
import { buffer, util } from '@kit.ArkTS';
import { CancelFlag, DavItem, RawBody, DAV_ROOT, clipName } from './WebDav';

export const GDRIVE_PREFIX: string = 'gdrive:';
const TOKEN_URL: string = 'https://oauth2.googleapis.com/token';
const API_BASE: string = 'https://www.googleapis.com/drive/v3';
const UPLOAD_BASE: string = 'https://www.googleapis.com/upload/drive/v3';
const FOLDER_MIME: string = 'application/vnd.google-apps.folder';
const MAX_DOWNLOAD: number = 16 * 1024 * 1024;
const encoder: util.TextEncoder = new util.TextEncoder();

export function isGDriveUser(user: string): boolean {
  return user.startsWith(GDRIVE_PREFIX);
}

interface DriveFileRow {
  id?: string;
  name?: string;
  modifiedTime?: string;
  size?: string;
}

interface DriveListResp {
  files?: DriveFileRow[];
}

interface DriveIdResp {
  id?: string;
}

interface OAuthTokenResp {
  access_token?: string;
  error?: string;
}

function bytesOf(s: string): Uint8Array {
  return encoder.encode(s);
}

function strOf(buf: ArrayBuffer): string {
  return buffer.from(buf).toString('utf-8');
}

function escapeQuery(s: string): string {
  return s.replace(/\\/g, '\\\\').replace(/'/g, "\\'");
}

function formatDate(raw: string): string {
  if (raw.length >= 16 && raw.charAt(10) === 'T') {
    return raw.substring(0, 10) + ' ' + raw.substring(11, 16);
  }
  return raw;
}

function checkCancel(cancel?: CancelFlag): void {
  if (cancel && cancel.cancelled) throw new Error('已取消');
}

function httpError(what: string, code: number): Error {
  if (code === 401) return new Error(what + '失败：Google Drive 授权已过期或无效（401）');
  if (code === 403) return new Error(what + '失败：Google Drive 权限不足或配额受限（403）');
  if (code === 404) return new Error(what + '失败：Google Drive 资源不存在（404）');
  return new Error(what + '失败（HTTP ' + code + '）');
}

async function sendRequest(
  url: string,
  method: http.RequestMethod,
  headers: Record<string, string>,
  extraData?: string | ArrayBuffer,
  cancel?: CancelFlag
): Promise<RawBody> {
  checkCancel(cancel);
  const req: http.HttpRequest = http.createHttp();
  try {
    const resp: http.HttpResponse = await req.request(url, {
      method: method,
      header: headers,
      extraData: extraData,
      expectDataType: http.HttpDataType.ARRAY_BUFFER,
      connectTimeout: 15000,
      readTimeout: 180000,
    });
    checkCancel(cancel);
    const out: RawBody = new RawBody();
    out.code = resp.responseCode;
    out.body = resp.result instanceof ArrayBuffer ? resp.result : new ArrayBuffer(0);
    return out;
  } finally {
    req.destroy();
  }
}

export class GoogleDriveClient {
  private directToken: boolean = false;
  private clientId: string = '';
  private clientSecret: string = '';
  private secretToken: string = '';

  constructor(user: string, password: string) {
    const rest: string = user.startsWith(GDRIVE_PREFIX) ? user.substring(GDRIVE_PREFIX.length) : '';
    if (rest === 'token') {
      this.directToken = true;
    } else {
      const colon: number = rest.indexOf(':');
      if (colon >= 0) {
        this.clientId = rest.substring(0, colon).trim();
        this.clientSecret = rest.substring(colon + 1).trim();
      } else {
        this.clientId = rest.trim();
      }
    }
    this.secretToken = password.trim();
  }

  private async accessToken(cancel?: CancelFlag): Promise<string> {
    if (this.secretToken.length === 0) throw new Error('请先填写 Google Drive 令牌');
    if (this.directToken) return this.secretToken;
    if (this.clientId.length === 0) throw new Error('请先填写 Google OAuth Client ID');
    let form: string = 'grant_type=refresh_token&client_id=' + encodeURIComponent(this.clientId)
      + '&refresh_token=' + encodeURIComponent(this.secretToken);
    if (this.clientSecret.length > 0) {
      form += '&client_secret=' + encodeURIComponent(this.clientSecret);
    }
    const headers: Record<string, string> = {
      'Content-Type': 'application/x-www-form-urlencoded',
      'Accept-Encoding': 'identity',
      'User-Agent': 'MHRelink',
    };
    const resp: RawBody = await sendRequest(TOKEN_URL, http.RequestMethod.POST, headers, form, cancel);
    const parsed: OAuthTokenResp = JSON.parse(strOf(resp.body)) as OAuthTokenResp;
    if (resp.code !== 200) {
      if (parsed.error === 'invalid_grant') {
        throw new Error('Google 授权令牌已失效（invalid_grant），请重新登录');
      }
      throw new Error('Google OAuth 令牌刷新失败（HTTP ' + resp.code + '）');
    }
    if (!parsed.access_token || parsed.access_token.length === 0) {
      throw new Error('Google OAuth 响应缺少 access_token');
    }
    return parsed.access_token;
  }

  private authHeaders(token: string, contentType?: string): Record<string, string> {
    const h: Record<string, string> = {
      'Authorization': 'Bearer ' + token,
      'Accept-Encoding': 'identity',
      'User-Agent': 'MHRelink',
    };
    if (contentType) h['Content-Type'] = contentType;
    return h;
  }

  private async findChild(
    token: string,
    parentId: string,
    name: string,
    folderOnly: boolean,
    cancel?: CancelFlag
  ): Promise<string | null> {
    const q: string = "name='" + escapeQuery(name) + "' and '" + parentId
      + "' in parents and trashed=false and mimeType" + (folderOnly ? "='" : "!='") + FOLDER_MIME + "'";
    const url: string = API_BASE + '/files?q=' + encodeURIComponent(q)
      + '&fields=files(id,name)&pageSize=1&spaces=drive';
    const resp: RawBody = await sendRequest(url, http.RequestMethod.GET, this.authHeaders(token), undefined, cancel);
    if (resp.code !== 200) throw httpError('查询目录', resp.code);
    const data: DriveListResp = JSON.parse(strOf(resp.body)) as DriveListResp;
    if (!data.files || data.files.length === 0 || !data.files[0].id) return null;
    return data.files[0].id;
  }

  private async ensureFolder(token: string, parentId: string, name: string, cancel?: CancelFlag): Promise<string> {
    const existing: string | null = await this.findChild(token, parentId, name, true, cancel);
    if (existing !== null) return existing;
    const body: string = JSON.stringify({
      name: name,
      mimeType: FOLDER_MIME,
      parents: [parentId],
    });
    const url: string = API_BASE + '/files?fields=id';
    const resp: RawBody = await sendRequest(
      url,
      http.RequestMethod.POST,
      this.authHeaders(token, 'application/json; charset=utf-8'),
      body,
      cancel
    );
    if (resp.code !== 200 && resp.code !== 201) throw httpError('创建目录', resp.code);
    const data: DriveIdResp = JSON.parse(strOf(resp.body)) as DriveIdResp;
    if (!data.id || data.id.length === 0) throw new Error('创建 Google Drive 文件夹失败');
    return data.id;
  }

  private async resolveFolder(token: string, folder: string, create: boolean, cancel?: CancelFlag): Promise<string | null> {
    const rootId: string | null = create
      ? await this.ensureFolder(token, 'root', DAV_ROOT, cancel)
      : await this.findChild(token, 'root', DAV_ROOT, true, cancel);
    if (rootId === null) return null;
    return create
      ? await this.ensureFolder(token, rootId, folder, cancel)
      : await this.findChild(token, rootId, folder, true, cancel);
  }

  async test(cancel?: CancelFlag): Promise<void> {
    const token: string = await this.accessToken(cancel);
    const url: string = API_BASE + '/files?pageSize=1&fields=files(id)&spaces=drive';
    const resp: RawBody = await sendRequest(url, http.RequestMethod.GET, this.authHeaders(token), undefined, cancel);
    if (resp.code !== 200) throw httpError('连接', resp.code);
  }

  async list(folder: string, cancel?: CancelFlag): Promise<DavItem[]> {
    const token: string = await this.accessToken(cancel);
    const folderId: string | null = await this.resolveFolder(token, folder, false, cancel);
    if (folderId === null) return [];
    const q: string = "'" + folderId + "' in parents and trashed=false and mimeType!='" + FOLDER_MIME + "'";
    const url: string = API_BASE + '/files?q=' + encodeURIComponent(q)
      + '&fields=files(id,name,modifiedTime,size)&orderBy=modifiedTime%20desc&pageSize=500&spaces=drive';
    const resp: RawBody = await sendRequest(url, http.RequestMethod.GET, this.authHeaders(token), undefined, cancel);
    if (resp.code !== 200) throw httpError('读取云端列表', resp.code);
    const data: DriveListResp = JSON.parse(strOf(resp.body)) as DriveListResp;
    const out: DavItem[] = [];
    if (!data.files) return out;
    for (let i: number = 0; i < data.files.length; i++) {
      const row: DriveFileRow = data.files[i];
      const name: string = row.name ? row.name : '';
      if (!clipName(name) || !name.toLowerCase().endsWith('.zip')) continue;
      const item: DavItem = new DavItem();
      item.name = name;
      item.modified = row.modifiedTime ? formatDate(row.modifiedTime) : '';
      const sz: number = row.size ? parseInt(row.size, 10) : 0;
      item.size = isNaN(sz) ? 0 : sz;
      out.push(item);
    }
    return out;
  }

  async upload(folder: string, name: string, bytes: Uint8Array, cancel?: CancelFlag): Promise<void> {
    if (!clipName(name)) throw new Error('文件名不合法');
    if (bytes.byteLength === 0 || bytes.byteLength > MAX_DOWNLOAD) throw new Error('上传数据大小超出允许范围');
    const token: string = await this.accessToken(cancel);
    const folderId: string | null = await this.resolveFolder(token, folder, true, cancel);
    if (folderId === null) throw new Error('无法创建 Google Drive 存档目录');
    const dup: string | null = await this.findChild(token, folderId, name, false, cancel);
    if (dup !== null) throw new Error('云端已有同名文件，未覆盖：' + name);

    const boundary: string = 'mhrelink_gdrive_boundary_7f3a9c';
    const meta: string = JSON.stringify({
      name: name,
      mimeType: 'application/zip',
      parents: [folderId],
    });
    const headBytes: Uint8Array = bytesOf(
      '--' + boundary + '\r\nContent-Type: application/json; charset=UTF-8\r\n\r\n'
      + meta + '\r\n--' + boundary + '\r\nContent-Type: application/zip\r\n\r\n'
    );
    const tailBytes: Uint8Array = bytesOf('\r\n--' + boundary + '--\r\n');
    const merged: Uint8Array = new Uint8Array(headBytes.byteLength + bytes.byteLength + tailBytes.byteLength);
    merged.set(headBytes, 0);
    merged.set(bytes, headBytes.byteLength);
    merged.set(tailBytes, headBytes.byteLength + bytes.byteLength);

    const url: string = UPLOAD_BASE + '/files?uploadType=multipart&fields=id,name,size';
    const resp: RawBody = await sendRequest(
      url,
      http.RequestMethod.POST,
      this.authHeaders(token, 'multipart/related; boundary=' + boundary),
      merged.buffer as ArrayBuffer,
      cancel
    );
    if (resp.code !== 200 && resp.code !== 201) throw httpError('上传', resp.code);
    const created: DriveIdResp = JSON.parse(strOf(resp.body)) as DriveIdResp;
    if (!created.id || created.id.length === 0) throw new Error('Google Drive 上传响应缺少文件 ID');

    const readBack: RawBody = await this.downloadById(token, created.id, cancel);
    if (readBack.body.byteLength !== bytes.byteLength) {
      throw new Error('上传后回读大小不一致，请刷新确认，不要重复上传');
    }
    const rb: Uint8Array = new Uint8Array(readBack.body);
    for (let i: number = 0; i < rb.length; i++) {
      if (rb[i] !== bytes[i]) throw new Error('上传后回读内容不一致，请刷新确认，不要重复上传');
    }
  }

  private async downloadById(token: string, fileId: string, cancel?: CancelFlag): Promise<RawBody> {
    const url: string = API_BASE + '/files/' + encodeURIComponent(fileId) + '?alt=media';
    const resp: RawBody = await sendRequest(url, http.RequestMethod.GET, this.authHeaders(token), undefined, cancel);
    if (resp.code !== 200) throw httpError('下载', resp.code);
    if (resp.body.byteLength < 22) throw new Error('下载内容太小，不是有效的 ZIP');
    if (resp.body.byteLength > MAX_DOWNLOAD) throw new Error('下载内容超过 16 MiB，拒绝处理');
    return resp;
  }

  async download(folder: string, name: string, cancel?: CancelFlag): Promise<RawBody> {
    const token: string = await this.accessToken(cancel);
    const folderId: string | null = await this.resolveFolder(token, folder, false, cancel);
    if (folderId === null) throw new Error('Google Drive 云端目录不存在');
    const fileId: string | null = await this.findChild(token, folderId, name, false, cancel);
    if (fileId === null) throw new Error('Google Drive 云端文件不存在：' + name);
    return await this.downloadById(token, fileId, cancel);
  }
}
