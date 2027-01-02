// SPDX-License-Identifier: MulanPSL-2.0
// Copyright (c) 2026 MEKCCK, MHRelink, and Contributors

//! Google Drive REST API v3 backend for MHGUXX-Relink cloud saves.
//!
//! Uses only `std`, `base64`, and `ureq` (zero extra crate dependencies) so offline
//! builds and `Cargo.lock` remain untouched.
//!
//! Credential encoding (reuses the existing `(user, password)` C ABI without breaking it):
//! - `user = "gdrive:token"`, `password = "<access_token>"`
//! - `user = "gdrive:<client_id>"`, `password = "<refresh_token>"`
//! - `user = "gdrive:<client_id>:<client_secret>"`, `password = "<refresh_token>"`
//!
//! Folder layout mirrors JianguoYun: `My Drive / MH存档 / {MHGU, MHXX, MHXXS}`.
//! Scope is minimal (`https://www.googleapis.com/auth/drive.file`), so only files and
//! folders created by MHGUXX-Relink are accessed.

use crate::xml::RemoteFile;
use crate::{convert, dav, save, zip, Error, Result, FOLDER_XX, FOLDER_XXS};
use base64::Engine as _;
use std::collections::hash_map::RandomState;
use std::collections::BTreeMap;
use std::hash::{BuildHasher, Hasher};
use std::io::{Read, Write};
use std::net::{SocketAddr, TcpListener};
use std::path::Path;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

const CONNECT_TIMEOUT: Duration = Duration::from_secs(15);
const OVERALL_TIMEOUT: Duration = Duration::from_secs(180);
const MAX_JSON: usize = 2 * 1024 * 1024;
const MAX_DOWNLOAD: usize = 16 * 1024 * 1024;
const USER_AGENT: &str = "MHGUXX-Relink/0.2 (cloud saves; gdrive)";
const ROOT_FOLDER_NAME: &str = "MH存档";
const FOLDER_MIME: &str = "application/vnd.google-apps.folder";
const DRIVE_SCOPE: &str = "https://www.googleapis.com/auth/drive.file";

pub const GDRIVE_PREFIX: &str = "gdrive:";

/// Returns true when the credential `user` selects the Google Drive backend.
pub fn is_gdrive_user(user: &str) -> bool {
    user.starts_with(GDRIVE_PREFIX)
}

#[derive(Debug, Clone)]
pub struct Endpoints {
    pub token_url: String,
    pub api_base: String,
    pub upload_base: String,
    pub auth_url: String,
}

impl Default for Endpoints {
    fn default() -> Self {
        Self {
            token_url: "https://oauth2.googleapis.com/token".to_owned(),
            api_base: "https://www.googleapis.com/drive/v3".to_owned(),
            upload_base: "https://www.googleapis.com/upload/drive/v3".to_owned(),
            auth_url: "https://accounts.google.com/o/oauth2/v2/auth".to_owned(),
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
enum AuthMode {
    DirectToken(String),
    RefreshToken {
        client_id: String,
        client_secret: String,
        refresh_token: String,
    },
}

fn parse_creds(user: &str, password: &str) -> Result<AuthMode> {
    let rest = user
        .strip_prefix(GDRIVE_PREFIX)
        .ok_or_else(|| Error::new("Google Drive 账号格式无效。"))?;
    if password.is_empty() {
        return Err(Error::new("请先登录 Google Drive 或填写有效令牌。"));
    }
    if user.len() > 1024 || password.len() > 4096 {
        return Err(Error::new("Google Drive 凭据过长。"));
    }
    if user.chars().any(|c| c.is_control()) || password.chars().any(|c| c.is_control()) {
        return Err(Error::new("Google Drive 凭据包含非法控制字符。"));
    }
    if rest == "token" {
        return Ok(AuthMode::DirectToken(password.to_owned()));
    }
    if rest.is_empty() {
        return Err(Error::new("请填写 Google OAuth Client ID。"));
    }
    let (client_id, client_secret) = match rest.split_once(':') {
        Some((cid, secret)) => (cid.trim(), secret.trim()),
        None => (rest.trim(), ""),
    };
    if client_id.is_empty() {
        return Err(Error::new("请填写 Google OAuth Client ID。"));
    }
    Ok(AuthMode::RefreshToken {
        client_id: client_id.to_owned(),
        client_secret: client_secret.to_owned(),
        refresh_token: password.to_owned(),
    })
}

pub struct GDriveCloud {
    auth: AuthMode,
    endpoints: Endpoints,
    started: Instant,
}

impl GDriveCloud {
    pub fn new(user: &str, password: &str) -> Result<Self> {
        Self::with_endpoints(user, password, Endpoints::default())
    }

    pub fn with_endpoints(user: &str, password: &str, endpoints: Endpoints) -> Result<Self> {
        let auth = parse_creds(user, password)?;
        Ok(Self {
            auth,
            endpoints,
            started: Instant::now(),
        })
    }

    fn remaining(&self) -> Result<Duration> {
        OVERALL_TIMEOUT
            .checked_sub(self.started.elapsed())
            .filter(|left| *left > Duration::from_millis(20))
            .ok_or_else(|| Error::new("Google Drive 操作超时。"))
    }

    fn agent(&self) -> Result<ureq::Agent> {
        let remaining = self.remaining()?;
        Ok(ureq::AgentBuilder::new()
            .timeout_connect(remaining.min(CONNECT_TIMEOUT))
            .timeout(remaining)
            .redirects(0)
            .user_agent(USER_AGENT)
            .build())
    }

    fn access_token(&self) -> Result<String> {
        match &self.auth {
            AuthMode::DirectToken(tok) => Ok(tok.clone()),
            AuthMode::RefreshToken {
                client_id,
                client_secret,
                refresh_token,
            } => {
                let mut form = format!(
                    "grant_type=refresh_token&client_id={}&refresh_token={}",
                    url_encode(client_id),
                    url_encode(refresh_token),
                );
                if !client_secret.is_empty() {
                    form.push_str("&client_secret=");
                    form.push_str(&url_encode(client_secret));
                }
                let agent = self.agent()?;
                let resp = agent
                    .post(&self.endpoints.token_url)
                    .set("Accept-Encoding", "identity")
                    .set("Content-Type", "application/x-www-form-urlencoded")
                    .send_bytes(form.as_bytes())
                    .map_err(request_error)?;
                let status = resp.status();
                let body = read_capped(resp, MAX_JSON)?;
                if status != 200 {
                    return Err(oauth_error(status, &body));
                }
                let json = Json::parse(&body)?;
                json.get_str("access_token")
                    .filter(|s| !s.is_empty())
                    .map(str::to_owned)
                    .ok_or_else(|| Error::new("Google OAuth 响应缺少 access_token。"))
            }
        }
    }

    fn get_json(&self, token: &str, url: &str) -> Result<Json> {
        let agent = self.agent()?;
        let resp = agent
            .get(url)
            .set("Authorization", &format!("Bearer {token}"))
            .set("Accept-Encoding", "identity")
            .call()
            .map_err(request_error)?;
        let status = resp.status();
        let body = read_capped(resp, MAX_JSON)?;
        if status != 200 {
            return Err(status_error(status));
        }
        Json::parse(&body)
    }

    fn get_bytes(&self, token: &str, url: &str) -> Result<Vec<u8>> {
        let agent = self.agent()?;
        let resp = agent
            .get(url)
            .set("Authorization", &format!("Bearer {token}"))
            .set("Accept-Encoding", "identity")
            .call()
            .map_err(request_error)?;
        let status = resp.status();
        if status != 200 {
            return Err(status_error(status));
        }
        read_capped(resp, MAX_DOWNLOAD)
    }

    fn find_child(&self, token: &str, parent_id: &str, name: &str, folder_only: bool) -> Result<Option<String>> {
        let escaped_name = escape_drive_query(name);
        let mut q = format!("name='{escaped_name}' and '{parent_id}' in parents and trashed=false");
        if folder_only {
            q.push_str(&format!(" and mimeType='{FOLDER_MIME}'"));
        } else {
            q.push_str(&format!(" and mimeType!='{FOLDER_MIME}'"));
        }
        let url = format!(
            "{}/files?q={}&fields=files(id,name)&pageSize=1&spaces=drive",
            self.endpoints.api_base,
            url_encode(&q)
        );
        let json = self.get_json(token, &url)?;
        let Some(files) = json.get_array("files") else {
            return Ok(None);
        };
        Ok(files.first().and_then(|f| f.get_str("id")).map(str::to_owned))
    }

    fn ensure_folder(&self, token: &str, parent_id: &str, name: &str) -> Result<String> {
        if let Some(id) = self.find_child(token, parent_id, name, true)? {
            return Ok(id);
        }
        let body = format!(
            "{{\"name\":{},\"mimeType\":{},\"parents\":[{}]}}",
            json_quote(name),
            json_quote(FOLDER_MIME),
            json_quote(parent_id),
        );
        let url = format!("{}/files?fields=id", self.endpoints.api_base);
        let agent = self.agent()?;
        let resp = agent
            .post(&url)
            .set("Authorization", &format!("Bearer {token}"))
            .set("Accept-Encoding", "identity")
            .set("Content-Type", "application/json; charset=utf-8")
            .send_bytes(body.as_bytes())
            .map_err(request_error)?;
        let status = resp.status();
        let data = read_capped(resp, MAX_JSON)?;
        if status != 200 && status != 201 {
            return Err(status_error(status));
        }
        let json = Json::parse(&data)?;
        json.get_str("id")
            .filter(|s| !s.is_empty())
            .map(str::to_owned)
            .ok_or_else(|| Error::new("创建 Google Drive 文件夹失败。"))
    }

    fn resolve_folder(&self, token: &str, folder: &str, create: bool) -> Result<Option<String>> {
        let _ = crate::folder_path(folder)?;
        let root_id = if create {
            self.ensure_folder(token, "root", ROOT_FOLDER_NAME)?
        } else {
            match self.find_child(token, "root", ROOT_FOLDER_NAME, true)? {
                Some(id) => id,
                None => return Ok(None),
            }
        };
        if create {
            Ok(Some(self.ensure_folder(token, &root_id, folder)?))
        } else {
            self.find_child(token, &root_id, folder, true)
        }
    }

    /// Verify Google Drive credentials with a minimal `files?pageSize=1` call.
    pub fn test(&self) -> Result<()> {
        let token = self.access_token()?;
        let url = format!(
            "{}/files?pageSize=1&fields=files(id)&spaces=drive",
            self.endpoints.api_base
        );
        let _ = self.get_json(&token, &url)?;
        Ok(())
    }

    /// List `.zip` files in `MH存档/<folder>`, newest first, at most `max` items.
    pub fn list(&self, folder: &str, max: usize) -> Result<Vec<RemoteFile>> {
        let _ = crate::folder_path(folder)?;
        let token = self.access_token()?;
        let Some(folder_id) = self.resolve_folder(&token, folder, false)? else {
            return Ok(Vec::new());
        };
        let q = format!(
            "'{folder_id}' in parents and trashed=false and mimeType!='{FOLDER_MIME}'"
        );
        let page_size = max.clamp(1, 500);
        let url = format!(
            "{}/files?q={}&fields=files(id,name,modifiedTime,size)&orderBy=modifiedTime%20desc&pageSize={page_size}&spaces=drive",
            self.endpoints.api_base,
            url_encode(&q),
        );
        let json = self.get_json(&token, &url)?;
        let Some(files) = json.get_array("files") else {
            return Ok(Vec::new());
        };
        let mut out = Vec::new();
        for item in files {
            if out.len() >= max {
                break;
            }
            let Some(name) = item.get_str("name") else {
                continue;
            };
            if dav::validate_name(name).is_err() {
                continue;
            }
            if !name.to_ascii_lowercase().ends_with(".zip") {
                continue;
            }
            let modified = item
                .get_str("modifiedTime")
                .map(format_rfc3339)
                .unwrap_or_default();
            let size = item
                .get_str("size")
                .and_then(|s| s.parse::<i64>().ok())
                .or_else(|| item.get_i64("size"))
                .unwrap_or(0);
            out.push(RemoteFile::new(name.to_owned(), modified, size));
        }
        Ok(out)
    }

    /// Upload a validated save ZIP to `MH存档/<folder>/<name>`, refusing overwrite, then read back to verify.
    pub fn upload(
        &self,
        folder: &str,
        save_path: &Path,
        template: Option<&Path>,
        name: &str,
    ) -> Result<()> {
        let _ = crate::folder_path(folder)?;
        dav::validate_name(name)?;
        let payload = if folder == FOLDER_XXS {
            save::read_xxs(save_path)?
        } else {
            let gu = save::read_gu(save_path)?;
            if folder == FOLDER_XX {
                let template_path = template
                    .ok_or_else(|| Error::new("上传 MHXX 云存档需要提供 3DS MHXX 模板文件。"))?;
                let xx_template = save::read_xx(template_path)?;
                convert::gu_to_xx(&gu, &xx_template)?
            } else {
                gu
            }
        };
        let archive = zip::pack_system(&payload)?;
        let token = self.access_token()?;
        let folder_id = self
            .resolve_folder(&token, folder, true)?
            .ok_or_else(|| Error::new("无法创建 Google Drive 存档目录。"))?;
        if self.find_child(&token, &folder_id, name, false)?.is_some() {
            return Err(Error::new("云端已有同名文件，未覆盖。"));
        }

        let boundary = "mhrelink_gdrive_boundary_7f3a9c";
        let metadata = format!(
            "{{\"name\":{},\"mimeType\":\"application/zip\",\"parents\":[{}]}}",
            json_quote(name),
            json_quote(&folder_id),
        );
        let mut body = Vec::with_capacity(metadata.len() + archive.len() + 256);
        body.extend_from_slice(
            format!(
                "--{boundary}\r\nContent-Type: application/json; charset=UTF-8\r\n\r\n{metadata}\r\n--{boundary}\r\nContent-Type: application/zip\r\n\r\n"
            )
            .as_bytes(),
        );
        body.extend_from_slice(&archive);
        body.extend_from_slice(format!("\r\n--{boundary}--\r\n").as_bytes());

        let url = format!(
            "{}/files?uploadType=multipart&fields=id,name,size",
            self.endpoints.upload_base
        );
        let agent = self.agent()?;
        let resp = agent
            .post(&url)
            .set("Authorization", &format!("Bearer {token}"))
            .set("Accept-Encoding", "identity")
            .set(
                "Content-Type",
                &format!("multipart/related; boundary={boundary}"),
            )
            .send_bytes(&body)
            .map_err(request_error)?;
        let status = resp.status();
        let resp_body = read_capped(resp, MAX_JSON)?;
        if status != 200 && status != 201 {
            return Err(status_error(status));
        }
        let json = Json::parse(&resp_body)?;
        let file_id = json
            .get_str("id")
            .filter(|s| !s.is_empty())
            .ok_or_else(|| Error::new("Google Drive 上传响应缺少文件 ID。"))?;

        // Read-back verification (same integrity guarantee as JianguoYun WebDAV).
        let readback_url = format!("{}/files/{}?alt=media", self.endpoints.api_base, url_encode(file_id));
        let downloaded = self.get_bytes(&token, &readback_url)?;
        if downloaded != archive {
            return Err(Error::new("上传后回读校验不一致，请重新上传。"));
        }
        Ok(())
    }

    /// Download `MH存档/<folder>/<remote_name>`, validate/convert, and atomically write `save_path`.
    pub fn download(
        &self,
        folder: &str,
        remote_name: &str,
        save_path: &Path,
        template: Option<&Path>,
    ) -> Result<()> {
        let _ = crate::folder_path(folder)?;
        dav::validate_name(remote_name)?;
        let gu_template = if folder == FOLDER_XX {
            let template_path = template
                .ok_or_else(|| Error::new("下载 MHXX 云存档需要提供当前 MHGU 存档作为模板。"))?;
            Some(save::read_gu(template_path)?)
        } else {
            None
        };
        let token = self.access_token()?;
        let folder_id = self
            .resolve_folder(&token, folder, false)?
            .ok_or_else(|| Error::new("Google Drive 云端存档目录不存在。"))?;
        let file_id = self
            .find_child(&token, &folder_id, remote_name, false)?
            .ok_or_else(|| Error::new("Google Drive 云端文件不存在。"))?;
        let media_url = format!(
            "{}/files/{}?alt=media",
            self.endpoints.api_base,
            url_encode(&file_id)
        );
        let archive = self.get_bytes(&token, &media_url)?;
        let expected = if folder == FOLDER_XXS {
            save::XXS_SIZE
        } else if folder == FOLDER_XX {
            save::XX_SIZE
        } else {
            save::GU_SIZE
        };
        let extracted = zip::extract_system(&archive, expected)?;
        if folder == FOLDER_XXS {
            save::validate_xxs(&extracted)?;
            save::write_atomic_xxs(save_path, &extracted)
        } else if folder == FOLDER_XX {
            save::validate_xx(&extracted)?;
            let gu = convert::xx_to_gu(&extracted, gu_template.as_deref().unwrap())?;
            save::write_atomic_gu(save_path, &gu)
        } else {
            save::validate_gu(&extracted)?;
            save::write_atomic_gu(save_path, &extracted)
        }
    }
}

/// Interactive desktop OAuth 2.0 PKCE loopback sign-in. Returns the `refresh_token`.
pub fn oauth_pkce_sign_in(client_id: &str, client_secret: &str) -> Result<String> {
    oauth_pkce_sign_in_with(client_id, client_secret, &Endpoints::default(), open_browser)
}

fn oauth_pkce_sign_in_with<F>(
    client_id: &str,
    client_secret: &str,
    endpoints: &Endpoints,
    launcher: F,
) -> Result<String>
where
    F: FnOnce(&str) -> Result<()>,
{
    let client_id = client_id.trim();
    let client_secret = client_secret.trim();
    if client_id.is_empty() {
        return Err(Error::new("请先填写 Google OAuth Client ID。"));
    }
    if client_id.chars().any(|c| c.is_control()) || client_secret.chars().any(|c| c.is_control()) {
        return Err(Error::new("Google OAuth Client ID/Secret 包含非法字符。"));
    }
    let listener = TcpListener::bind(SocketAddr::from(([127, 0, 0, 1], 0)))
        .map_err(|_| Error::new("无法监听本地回调端口（127.0.0.1）。"))?;
    let port = listener
        .local_addr()
        .map_err(|_| Error::new("无法获取本地回调端口。"))?
        .port();
    listener
        .set_nonblocking(true)
        .map_err(|_| Error::new("无法配置本地回调套接字。"))?;

    let redirect_uri = format!("http://127.0.0.1:{port}");
    let verifier = random_urlsafe_token(48);
    let challenge = pkce_s256_challenge(&verifier);
    let state = random_urlsafe_token(24);
    let auth_url = format!(
        "{}?client_id={}&redirect_uri={}&response_type=code&scope={}&access_type=offline&prompt=consent&code_challenge={}&code_challenge_method=S256&state={}",
        endpoints.auth_url,
        url_encode(client_id),
        url_encode(&redirect_uri),
        url_encode(DRIVE_SCOPE),
        url_encode(&challenge),
        url_encode(&state),
    );
    launcher(&auth_url)?;

    let deadline = Instant::now() + OVERALL_TIMEOUT;
    let code = loop {
        if Instant::now() >= deadline {
            return Err(Error::new("等待 Google 浏览器登录回调超时（180 秒）。"));
        }
        match listener.accept() {
            Ok((mut stream, _)) => {
                let _ = stream.set_read_timeout(Some(Duration::from_secs(10)));
                let mut buf = [0u8; 4096];
                let n = stream.read(&mut buf).unwrap_or(0);
                let req = String::from_utf8_lossy(&buf[..n]);
                let target = req
                    .lines()
                    .next()
                    .and_then(|line| line.split_whitespace().nth(1))
                    .unwrap_or("");
                if target == "/favicon.ico" {
                    let _ = stream.write_all(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    continue;
                }
                let query = target.split_once('?').map(|(_, q)| q).unwrap_or("");
                let params = parse_query(query);
                if let Some(err) = params.get("error") {
                    let _ = write_html_response(&mut stream, "400 Bad Request", "Google Drive 授权已取消，可关闭此页面。");
                    return Err(Error::new(format!("Google 授权失败：{err}")));
                }
                let got_state = params.get("state").map(String::as_str).unwrap_or("");
                let got_code = params.get("code").map(String::as_str).unwrap_or("");
                if got_state != state || got_code.is_empty() {
                    let _ = write_html_response(&mut stream, "400 Bad Request", "回调参数无效，请返回游戏重试。");
                    continue;
                }
                let _ = write_html_response(
                    &mut stream,
                    "200 OK",
                    "MHGUXX-Relink Google Drive 授权成功，请关闭此页面并返回游戏。",
                );
                break got_code.to_owned();
            }
            Err(e) if e.kind() == std::io::ErrorKind::WouldBlock => {
                std::thread::sleep(Duration::from_millis(50));
            }
            Err(_) => return Err(Error::new("读取本地授权回调失败。")),
        }
    };

    let mut form = format!(
        "grant_type=authorization_code&code={}&client_id={}&redirect_uri={}&code_verifier={}",
        url_encode(&code),
        url_encode(client_id),
        url_encode(&redirect_uri),
        url_encode(&verifier),
    );
    if !client_secret.is_empty() {
        form.push_str("&client_secret=");
        form.push_str(&url_encode(client_secret));
    }
    let agent = ureq::AgentBuilder::new()
        .timeout_connect(CONNECT_TIMEOUT)
        .timeout(Duration::from_secs(30))
        .redirects(0)
        .user_agent(USER_AGENT)
        .build();
    let resp = agent
        .post(&endpoints.token_url)
        .set("Accept-Encoding", "identity")
        .set("Content-Type", "application/x-www-form-urlencoded")
        .send_bytes(form.as_bytes())
        .map_err(request_error)?;
    let status = resp.status();
    let body = read_capped(resp, MAX_JSON)?;
    if status != 200 {
        return Err(oauth_error(status, &body));
    }
    let json = Json::parse(&body)?;
    if let Some(rt) = json.get_str("refresh_token").filter(|s| !s.is_empty()) {
        return Ok(rt.to_owned());
    }
    Err(Error::new("Google 未返回 refresh_token，请移除旧授权后重新登录。"))
}

fn write_html_response(stream: &mut std::net::TcpStream, status: &str, msg: &str) -> std::io::Result<()> {
    let html = format!(
        "<!doctype html><html><head><meta charset=\"utf-8\"><title>MHGUXX-Relink</title></head><body style=\"font-family:sans-serif;padding:2rem;background:#111;color:#eee\"><h2>{msg}</h2></body></html>"
    );
    let resp = format!(
        "HTTP/1.1 {status}\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{html}",
        html.len()
    );
    stream.write_all(resp.as_bytes())
}

fn open_browser(url: &str) -> Result<()> {
    #[cfg(target_os = "windows")]
    let status = std::process::Command::new("cmd")
        .args(["/C", "start", "", url])
        .status();
    #[cfg(target_os = "macos")]
    let status = std::process::Command::new("open").arg(url).status();
    #[cfg(all(unix, not(target_os = "macos")))]
    let status = std::process::Command::new("xdg-open").arg(url).status();

    match status {
        Ok(s) if s.success() => Ok(()),
        _ => Err(Error::new("无法自动打开系统浏览器，请检查系统浏览器设置。")),
    }
}

fn random_urlsafe_token(byte_len: usize) -> String {
    let mut bytes = Vec::with_capacity(byte_len);
    let mut counter: u64 = 0;
    while bytes.len() < byte_len {
        let state = RandomState::new();
        let mut hasher = state.build_hasher();
        let nanos = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map(|d| d.as_nanos() as u64)
            .unwrap_or(0);
        hasher.write_u64(nanos ^ counter.wrapping_mul(0x9E37_79B9_7F4A_7C15));
        hasher.write_u32(std::process::id());
        bytes.extend_from_slice(&hasher.finish().to_le_bytes());
        counter += 1;
    }
    bytes.truncate(byte_len);
    base64::engine::general_purpose::URL_SAFE_NO_PAD.encode(&bytes)
}

pub fn pkce_s256_challenge(verifier: &str) -> String {
    let digest = sha256(verifier.as_bytes());
    base64::engine::general_purpose::URL_SAFE_NO_PAD.encode(digest)
}

fn sha256(data: &[u8]) -> [u8; 32] {
    const K: [u32; 64] = [
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    ];
    let mut h: [u32; 8] = [
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    ];
    let bit_len = (data.len() as u64).wrapping_mul(8);
    let mut msg = data.to_vec();
    msg.push(0x80);
    while (msg.len() % 64) != 56 {
        msg.push(0);
    }
    msg.extend_from_slice(&bit_len.to_be_bytes());
    for chunk in msg.chunks_exact(64) {
        let mut w = [0u32; 64];
        for i in 0..16 {
            w[i] = u32::from_be_bytes([chunk[4 * i], chunk[4 * i + 1], chunk[4 * i + 2], chunk[4 * i + 3]]);
        }
        for i in 16..64 {
            let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
            let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16].wrapping_add(s0).wrapping_add(w[i - 7]).wrapping_add(s1);
        }
        let [mut a, mut b, mut c, mut d, mut e, mut f, mut g, mut hh] = h;
        for i in 0..64 {
            let s1 = e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25);
            let ch = (e & f) ^ ((!e) & g);
            let t1 = hh.wrapping_add(s1).wrapping_add(ch).wrapping_add(K[i]).wrapping_add(w[i]);
            let s0 = a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22);
            let maj = (a & b) ^ (a & c) ^ (b & c);
            let t2 = s0.wrapping_add(maj);
            hh = g;
            g = f;
            f = e;
            e = d.wrapping_add(t1);
            d = c;
            c = b;
            b = a;
            a = t1.wrapping_add(t2);
        }
        let delta = [a, b, c, d, e, f, g, hh];
        for i in 0..8 {
            h[i] = h[i].wrapping_add(delta[i]);
        }
    }
    let mut out = [0u8; 32];
    for (i, word) in h.iter().enumerate() {
        out[4 * i..4 * i + 4].copy_from_slice(&word.to_be_bytes());
    }
    out
}

fn escape_drive_query(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    for ch in s.chars() {
        if ch == '\\' || ch == '\'' {
            out.push('\\');
        }
        out.push(ch);
    }
    out
}

fn url_encode(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    for b in s.bytes() {
        if b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.' | b'~') {
            out.push(b as char);
        } else {
            out.push('%');
            const HEX: &[u8; 16] = b"0123456789ABCDEF";
            out.push(HEX[(b >> 4) as usize] as char);
            out.push(HEX[(b & 0x0F) as usize] as char);
        }
    }
    out
}

fn url_decode(s: &str) -> String {
    let bytes = s.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'+' {
            out.push(b' ');
            i += 1;
        } else if bytes[i] == b'%' && i + 2 < bytes.len() {
            let hi = (bytes[i + 1] as char).to_digit(16);
            let lo = (bytes[i + 2] as char).to_digit(16);
            if let (Some(h), Some(l)) = (hi, lo) {
                out.push(((h << 4) | l) as u8);
                i += 3;
                continue;
            }
            out.push(bytes[i]);
            i += 1;
        } else {
            out.push(bytes[i]);
            i += 1;
        }
    }
    String::from_utf8_lossy(&out).into_owned()
}

fn parse_query(query: &str) -> BTreeMap<String, String> {
    let mut map = BTreeMap::new();
    for pair in query.split('&') {
        if pair.is_empty() {
            continue;
        }
        let (k, v) = pair.split_once('=').unwrap_or((pair, ""));
        map.insert(url_decode(k), url_decode(v));
    }
    map
}

fn json_quote(s: &str) -> String {
    let mut out = String::with_capacity(s.len() + 2);
    out.push('"');
    for ch in s.chars() {
        match ch {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out.push('"');
    out
}

fn format_rfc3339(s: &str) -> String {
    // "2027-01-02T12:34:56.789Z" -> "2027-01-02 12:34"
    if s.len() >= 16 && s.as_bytes()[10] == b'T' {
        return format!("{} {}", &s[..10], &s[11..16]);
    }
    s.to_owned()
}

fn read_capped(response: ureq::Response, limit: usize) -> Result<Vec<u8>> {
    let mut reader = response.into_reader().take((limit as u64) + 1);
    let mut buf = Vec::new();
    reader
        .read_to_end(&mut buf)
        .map_err(|_| Error::new("读取 Google Drive 响应失败。"))?;
    if buf.len() > limit {
        return Err(Error::new("Google Drive 响应超出安全大小上限。"));
    }
    Ok(buf)
}

fn request_error(err: ureq::Error) -> Error {
    match err {
        ureq::Error::Status(code, _) => status_error(code),
        ureq::Error::Transport(_) => Error::new("无法连接 Google Drive，请检查网络或代理设置。"),
    }
}

fn status_error(status: u16) -> Error {
    match status {
        401 => Error::new("Google Drive 授权已过期或无效（401），请重新登录。"),
        403 => Error::new("Google Drive 权限不足或配额受限（403）。"),
        404 => Error::new("Google Drive 云端文件或目录不存在（404）。"),
        429 => Error::new("Google Drive 请求过于频繁（429），请稍后再试。"),
        s => Error::new(format!("Google Drive 返回异常状态（HTTP {s}）。")),
    }
}

fn oauth_error(status: u16, body: &[u8]) -> Error {
    if let Ok(json) = Json::parse(body) {
        if let Some(err) = json.get_str("error") {
            if err == "invalid_grant" {
                return Error::new("Google 授权令牌已失效（invalid_grant），请重新登录。");
            }
            return Error::new(format!("Google OAuth 错误（{err}，HTTP {status}）。"));
        }
    }
    status_error(status)
}

// --- Minimal read-only JSON parser (zero external crate dependencies) ---

#[derive(Debug, Clone, PartialEq)]
enum Json {
    Null,
    Bool(bool),
    Number(f64, i64),
    Str(String),
    Array(Vec<Json>),
    Object(BTreeMap<String, Json>),
}

impl Json {
    fn parse(input: &[u8]) -> Result<Self> {
        let s = std::str::from_utf8(input).map_err(|_| Error::new("Google Drive 返回非 UTF-8 JSON。"))?;
        let mut p = JsonParser { s: s.as_bytes(), pos: 0 };
        let val = p.parse_value(0)?;
        p.skip_ws();
        if p.pos != p.s.len() {
            return Err(Error::new("Google Drive 返回了多余的 JSON 数据。"));
        }
        Ok(val)
    }

    fn get(&self, key: &str) -> Option<&Json> {
        match self {
            Json::Object(map) => map.get(key),
            _ => None,
        }
    }

    fn get_str(&self, key: &str) -> Option<&str> {
        match self.get(key) {
            Some(Json::Str(s)) => Some(s.as_str()),
            _ => None,
        }
    }

    fn get_i64(&self, key: &str) -> Option<i64> {
        match self.get(key) {
            Some(Json::Number(_, i)) => Some(*i),
            _ => None,
        }
    }

    fn get_array(&self, key: &str) -> Option<&[Json]> {
        match self.get(key) {
            Some(Json::Array(a)) => Some(a.as_slice()),
            _ => None,
        }
    }
}

struct JsonParser<'a> {
    s: &'a [u8],
    pos: usize,
}

impl<'a> JsonParser<'a> {
    fn skip_ws(&mut self) {
        while self.pos < self.s.len() && matches!(self.s[self.pos], b' ' | b'\t' | b'\r' | b'\n') {
            self.pos += 1;
        }
    }

    fn peek(&self) -> Option<u8> {
        self.s.get(self.pos).copied()
    }

    fn parse_value(&mut self, depth: usize) -> Result<Json> {
        if depth > 32 {
            return Err(Error::new("Google Drive JSON 嵌套过深。"));
        }
        self.skip_ws();
        match self.peek() {
            Some(b'{') => self.parse_object(depth + 1),
            Some(b'[') => self.parse_array(depth + 1),
            Some(b'"') => Ok(Json::Str(self.parse_string()?)),
            Some(b't') if self.s[self.pos..].starts_with(b"true") => {
                self.pos += 4;
                Ok(Json::Bool(true))
            }
            Some(b'f') if self.s[self.pos..].starts_with(b"false") => {
                self.pos += 5;
                Ok(Json::Bool(false))
            }
            Some(b'n') if self.s[self.pos..].starts_with(b"null") => {
                self.pos += 4;
                Ok(Json::Null)
            }
            Some(b'-' | b'0'..=b'9') => self.parse_number(),
            _ => Err(Error::new("Google Drive JSON 格式无效。")),
        }
    }

    fn parse_object(&mut self, depth: usize) -> Result<Json> {
        self.pos += 1; // '{'
        let mut map = BTreeMap::new();
        self.skip_ws();
        if self.peek() == Some(b'}') {
            self.pos += 1;
            return Ok(Json::Object(map));
        }
        loop {
            self.skip_ws();
            if self.peek() != Some(b'"') {
                return Err(Error::new("Google Drive JSON 对象键无效。"));
            }
            let key = self.parse_string()?;
            self.skip_ws();
            if self.peek() != Some(b':') {
                return Err(Error::new("Google Drive JSON 缺少冒号。"));
            }
            self.pos += 1;
            let val = self.parse_value(depth)?;
            map.insert(key, val);
            self.skip_ws();
            match self.peek() {
                Some(b',') => self.pos += 1,
                Some(b'}') => {
                    self.pos += 1;
                    return Ok(Json::Object(map));
                }
                _ => return Err(Error::new("Google Drive JSON 对象未正确结束。")),
            }
        }
    }

    fn parse_array(&mut self, depth: usize) -> Result<Json> {
        self.pos += 1; // '['
        let mut arr = Vec::new();
        self.skip_ws();
        if self.peek() == Some(b']') {
            self.pos += 1;
            return Ok(Json::Array(arr));
        }
        loop {
            arr.push(self.parse_value(depth)?);
            self.skip_ws();
            match self.peek() {
                Some(b',') => self.pos += 1,
                Some(b']') => {
                    self.pos += 1;
                    return Ok(Json::Array(arr));
                }
                _ => return Err(Error::new("Google Drive JSON 数组未正确结束。")),
            }
        }
    }

    fn parse_string(&mut self) -> Result<String> {
        self.pos += 1; // '"'
        let mut out = String::new();
        while self.pos < self.s.len() {
            let b = self.s[self.pos];
            self.pos += 1;
            if b == b'"' {
                return Ok(out);
            }
            if b == b'\\' {
                if self.pos >= self.s.len() {
                    return Err(Error::new("Google Drive JSON 转义不完整。"));
                }
                let esc = self.s[self.pos];
                self.pos += 1;
                match esc {
                    b'"' => out.push('"'),
                    b'\\' => out.push('\\'),
                    b'/' => out.push('/'),
                    b'b' => out.push('\x08'),
                    b'f' => out.push('\x0C'),
                    b'n' => out.push('\n'),
                    b'r' => out.push('\r'),
                    b't' => out.push('\t'),
                    b'u' => {
                        if self.pos + 4 > self.s.len() {
                            return Err(Error::new("Google Drive JSON Unicode 转义无效。"));
                        }
                        let hex = std::str::from_utf8(&self.s[self.pos..self.pos + 4])
                            .map_err(|_| Error::new("Google Drive JSON Unicode 转义无效。"))?;
                        self.pos += 4;
                        let code = u32::from_str_radix(hex, 16)
                            .map_err(|_| Error::new("Google Drive JSON Unicode 转义无效。"))?;
                        if let Some(ch) = char::from_u32(code) {
                            out.push(ch);
                        }
                    }
                    _ => return Err(Error::new("Google Drive JSON 转义字符未知。")),
                }
            } else if b < 0x20 {
                return Err(Error::new("Google Drive JSON 字符串包含控制字符。"));
            } else {
                // Copy UTF-8 character safely
                let start = self.pos - 1;
                let rest = std::str::from_utf8(&self.s[start..])
                    .map_err(|_| Error::new("Google Drive JSON UTF-8 无效。"))?;
                let ch = rest.chars().next().unwrap();
                out.push(ch);
                self.pos = start + ch.len_utf8();
            }
        }
        Err(Error::new("Google Drive JSON 字符串未闭合。"))
    }

    fn parse_number(&mut self) -> Result<Json> {
        let start = self.pos;
        if self.peek() == Some(b'-') {
            self.pos += 1;
        }
        while matches!(self.peek(), Some(b'0'..=b'9')) {
            self.pos += 1;
        }
        if self.peek() == Some(b'.') {
            self.pos += 1;
            while matches!(self.peek(), Some(b'0'..=b'9')) {
                self.pos += 1;
            }
        }
        if matches!(self.peek(), Some(b'e' | b'E')) {
            self.pos += 1;
            if matches!(self.peek(), Some(b'+' | b'-')) {
                self.pos += 1;
            }
            while matches!(self.peek(), Some(b'0'..=b'9')) {
                self.pos += 1;
            }
        }
        let slice = std::str::from_utf8(&self.s[start..self.pos])
            .map_err(|_| Error::new("Google Drive JSON 数字无效。"))?;
        let f: f64 = slice.parse().map_err(|_| Error::new("Google Drive JSON 数字无效。"))?;
        let i: i64 = slice.parse().unwrap_or(f as i64);
        Ok(Json::Number(f, i))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::{Arc, Mutex};

    #[test]
    fn sha256_matches_standard_vector() {
        let d = sha256(b"abc");
        let hex: String = d.iter().map(|b| format!("{b:02x}")).collect();
        assert_eq!(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    }

    #[test]
    fn pkce_challenge_is_url_safe_no_pad() {
        // RFC 7636 Appendix B test vector
        let verifier = "dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk";
        assert_eq!(pkce_s256_challenge(verifier), "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM");
    }

    #[test]
    fn credentials_parsing_covers_all_modes() {
        assert!(is_gdrive_user("gdrive:token"));
        assert!(!is_gdrive_user("user@example.com"));
        assert_eq!(
            parse_creds("gdrive:token", "ya29.abc").unwrap(),
            AuthMode::DirectToken("ya29.abc".to_owned())
        );
        assert_eq!(
            parse_creds("gdrive:my-client-id:my-secret", "1//refresh").unwrap(),
            AuthMode::RefreshToken {
                client_id: "my-client-id".to_owned(),
                client_secret: "my-secret".to_owned(),
                refresh_token: "1//refresh".to_owned(),
            }
        );
        assert!(parse_creds("gdrive:", "tok").is_err());
        assert!(parse_creds("gdrive:cid", "").is_err());
    }

    fn make_valid_gu() -> Vec<u8> {
        let mut data = vec![0u8; save::GU_SIZE];
        data[save::GU_MARK_OFFSET..save::GU_MARK_OFFSET + save::GU_MARK.len()]
            .copy_from_slice(&save::GU_MARK);
        data[0x100] = 0x42;
        data
    }

    #[test]
    fn mock_server_test_list_upload_download_roundtrip() {
        #[derive(Default)]
        struct MockState {
            folders: BTreeMap<(String, String), String>,
            files: BTreeMap<String, (String, String, Vec<u8>)>, // id -> (parent, name, bytes)
            next_id: usize,
        }
        let state = Arc::new(Mutex::new(MockState::default()));
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let addr = listener.local_addr().unwrap();
        let state_srv = Arc::clone(&state);

        let srv = std::thread::spawn(move || {
            for stream in listener.incoming().flatten() {
                let mut stream = stream;
                let mut raw = Vec::new();
                let mut buf = [0u8; 4096];
                let mut header_end = None;
                let mut content_len = 0usize;
                loop {
                    let n = stream.read(&mut buf).unwrap_or(0);
                    if n == 0 {
                        break;
                    }
                    raw.extend_from_slice(&buf[..n]);
                    if header_end.is_none() {
                        if let Some(pos) = raw.windows(4).position(|w| w == b"\r\n\r\n") {
                            header_end = Some(pos + 4);
                            let hdr = String::from_utf8_lossy(&raw[..pos]);
                            for line in hdr.lines() {
                                if let Some((k, v)) = line.split_once(':') {
                                    if k.eq_ignore_ascii_case("content-length") {
                                        content_len = v.trim().parse().unwrap_or(0);
                                    }
                                }
                            }
                        }
                    }
                    if let Some(end) = header_end {
                        if raw.len() >= end + content_len {
                            break;
                        }
                    }
                }
                let Some(end) = header_end else { continue };
                let hdr = String::from_utf8_lossy(&raw[..end - 4]).into_owned();
                let body = &raw[end..raw.len().min(end + content_len)];
                let first = hdr.lines().next().unwrap_or("");
                let mut parts = first.split_whitespace();
                let method = parts.next().unwrap_or("");
                let path = parts.next().unwrap_or("");

                if path == "/__stop" {
                    let _ = stream.write_all(b"HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    break;
                }

                let (status, ctype, resp_body): (&str, &str, Vec<u8>) = if method == "POST" && path == "/token" {
                    ("200 OK", "application/json", br#"{"access_token":"tok_fresh"}"#.to_vec())
                } else if method == "GET" && path.starts_with("/drive/v3/files?") {
                    let q_raw = path.split_once("q=").map(|(_, r)| r.split('&').next().unwrap_or("")).unwrap_or("");
                    let q = url_decode(q_raw);
                    let st = state_srv.lock().unwrap();
                    let mut items = Vec::new();
                    if q.is_empty() {
                        // test() call
                    } else if q.contains(&format!("mimeType='{FOLDER_MIME}'")) {
                        for ((parent, name), id) in &st.folders {
                            if q.contains(&format!("name='{name}'")) && q.contains(&format!("'{parent}' in parents")) {
                                items.push(format!("{{\"id\":\"{id}\",\"name\":{}}}", json_quote(name)));
                            }
                        }
                    } else {
                        for (id, (parent, name, data)) in &st.files {
                            let parent_ok = q.contains(&format!("'{parent}' in parents"));
                            let name_ok = !q.contains("name='") || q.contains(&format!("name='{name}'"));
                            if parent_ok && name_ok {
                                items.push(format!(
                                    "{{\"id\":\"{id}\",\"name\":{},\"modifiedTime\":\"2027-01-02T12:34:56Z\",\"size\":\"{}\"}}",
                                    json_quote(name),
                                    data.len()
                                ));
                            }
                        }
                    }
                    let json = format!("{{\"files\":[{}]}}", items.join(","));
                    ("200 OK", "application/json", json.into_bytes())
                } else if method == "POST" && path.starts_with("/drive/v3/files") {
                    let j = Json::parse(body).unwrap();
                    let name = j.get_str("name").unwrap().to_owned();
                    let parent = match j.get_array("parents").and_then(|a| a.first()) {
                        Some(Json::Str(s)) => s.clone(),
                        _ => "root".to_owned(),
                    };
                    let mut st = state_srv.lock().unwrap();
                    st.next_id += 1;
                    let id = format!("folder_{}", st.next_id);
                    st.folders.insert((parent, name), id.clone());
                    ("200 OK", "application/json", format!("{{\"id\":\"{id}\"}}").into_bytes())
                } else if method == "POST" && path.starts_with("/upload/drive/v3/files") {
                    let marker = b"--mhrelink_gdrive_boundary_7f3a9c";
                    let mut sections = Vec::new();
                    let mut start = 0;
                    while let Some(pos) = body[start..].windows(marker.len()).position(|w| w == marker) {
                        sections.push(&body[start..start + pos]);
                        start += pos + marker.len();
                    }
                    let meta_part = sections[1];
                    let meta_off = meta_part.windows(4).position(|w| w == b"\r\n\r\n").unwrap() + 4;
                    let meta_bytes = &meta_part[meta_off..meta_part.len() - 2];
                    let j = Json::parse(meta_bytes).unwrap();
                    let name = j.get_str("name").unwrap().to_owned();
                    let parent = match j.get_array("parents").and_then(|a| a.first()) {
                        Some(Json::Str(s)) => s.clone(),
                        _ => "root".to_owned(),
                    };
                    let zip_part = sections[2];
                    let zip_off = zip_part.windows(4).position(|w| w == b"\r\n\r\n").unwrap() + 4;
                    let zip_bytes = zip_part[zip_off..zip_part.len() - 2].to_vec();
                    let mut st = state_srv.lock().unwrap();
                    st.next_id += 1;
                    let id = format!("file_{}", st.next_id);
                    let len = zip_bytes.len();
                    st.files.insert(id.clone(), (parent, name.clone(), zip_bytes));
                    (
                        "200 OK",
                        "application/json",
                        format!("{{\"id\":\"{id}\",\"name\":{},\"size\":\"{len}\"}}", json_quote(&name)).into_bytes(),
                    )
                } else if method == "GET" && path.starts_with("/drive/v3/files/") && path.contains("alt=media") {
                    let id = path
                        .trim_start_matches("/drive/v3/files/")
                        .split('?')
                        .next()
                        .unwrap_or("");
                    let st = state_srv.lock().unwrap();
                    if let Some((_, _, bytes)) = st.files.get(id) {
                        ("200 OK", "application/zip", bytes.clone())
                    } else {
                        ("404 Not Found", "application/json", b"{}".to_vec())
                    }
                } else {
                    ("404 Not Found", "application/json", b"{}".to_vec())
                };

                let header = format!(
                    "HTTP/1.1 {status}\r\nContent-Type: {ctype}\r\nContent-Length: {}\r\nConnection: close\r\n\r\n",
                    resp_body.len()
                );
                let _ = stream.write_all(header.as_bytes());
                let _ = stream.write_all(&resp_body);
            }
        });

        let endpoints = Endpoints {
            token_url: format!("http://{addr}/token"),
            api_base: format!("http://{addr}/drive/v3"),
            upload_base: format!("http://{addr}/upload/drive/v3"),
            auth_url: format!("http://{addr}/auth"),
        };
        let cloud = GDriveCloud::with_endpoints("gdrive:cid-1:sec-1", "1//refresh-tok", endpoints.clone()).unwrap();
        cloud.test().unwrap();
        assert!(cloud.list("MHGU", 50).unwrap().is_empty());

        let tmp = std::env::temp_dir().join(format!("mhgu-gdrive-test-{}", std::process::id()));
        let _ = std::fs::create_dir_all(&tmp);
        let src_save = tmp.join("system");
        let dst_save = tmp.join("restored");
        let gu_bytes = make_valid_gu();
        std::fs::write(&src_save, &gu_bytes).unwrap();

        cloud.upload("MHGU", &src_save, None, "Relink_MHGU_100.zip").unwrap();
        // Duplicate filename must be refused (never overwrite)
        assert!(cloud.upload("MHGU", &src_save, None, "Relink_MHGU_100.zip").is_err());

        let listed = cloud.list("MHGU", 50).unwrap();
        assert_eq!(listed.len(), 1);
        assert_eq!(listed[0].name, "Relink_MHGU_100.zip");
        assert_eq!(listed[0].modified, "2027-01-02 12:34");

        cloud.download("MHGU", "Relink_MHGU_100.zip", &dst_save, None).unwrap();
        assert_eq!(std::fs::read(&dst_save).unwrap(), gu_bytes);

        let _ = ureq::get(&format!("http://{addr}/__stop")).call();
        let _ = srv.join();
        let _ = std::fs::remove_dir_all(&tmp);
    }
}
