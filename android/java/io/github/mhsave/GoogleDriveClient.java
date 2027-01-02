// SPDX-License-Identifier: MulanPSL-2.0
// Copyright (c) 2026 MEKCCK, MHRelink, and Contributors
package io.github.mhsave;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.time.Instant;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.TimeUnit;

import okhttp3.HttpUrl;
import okhttp3.MediaType;
import okhttp3.OkHttpClient;
import okhttp3.Request;
import okhttp3.RequestBody;
import okhttp3.Response;
import okhttp3.ResponseBody;

/**
 * Minimal Google Drive REST API v3 client for MHGUXX-Relink cloud saves.
 *
 * <p>Uses the same credential convention as PC ({@code cloud/pc/src/gdrive.rs}) and OHOS
 * ({@code GoogleDrive.ets}):</p>
 * <ul>
 *   <li>{@code user = "gdrive:token"}, {@code password = "<access_token>"}</li>
 *   <li>{@code user = "gdrive:<client_id>"}, {@code password = "<refresh_token>"}</li>
 *   <li>{@code user = "gdrive:<client_id>:<client_secret>"}, {@code password = "<refresh_token>"}</li>
 * </ul>
 *
 * <p>Uses only {@code okhttp3} and the Java standard library (no extra Android/JSON dependencies)
 * so both Android APK builds and standalone desktop JVM unit tests compile cleanly.</p>
 */
public final class GoogleDriveClient {
    public static final String PREFIX = "gdrive:";
    public static final String DEFAULT_TOKEN_URL = "https://oauth2.googleapis.com/token";
    public static final String DEFAULT_API_BASE = "https://www.googleapis.com/drive/v3";
    public static final String DEFAULT_UPLOAD_BASE = "https://www.googleapis.com/upload/drive/v3";

    private static final String ROOT_FOLDER = WebDavClient.ROOT;
    private static final String FOLDER_MIME = "application/vnd.google-apps.folder";
    private static final long CONNECT_SECONDS = 15;
    private static final long CALL_SECONDS = 180;
    private static final int MAX_JSON = 2 * 1024 * 1024;
    private static final int MAX_DOWNLOAD = 16 * 1024 * 1024;
    private static final int MAX_ITEMS = 500;
    private static final MediaType FORM = MediaType.parse("application/x-www-form-urlencoded; charset=utf-8");
    private static final MediaType JSON = MediaType.parse("application/json; charset=utf-8");
    private static final DateTimeFormatter DISPLAY_FMT =
            DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm", Locale.US).withZone(ZoneOffset.UTC);

    private final OkHttpClient http;
    private final String tokenUrl;
    private final String apiBase;
    private final String uploadBase;
    private final String clientId;
    private final String clientSecret;
    private final String secretToken;
    private final boolean directToken;

    public static boolean isGDriveUser(String user) {
        return user != null && user.startsWith(PREFIX);
    }

    public GoogleDriveClient(String user, String password) {
        this(user, password, DEFAULT_TOKEN_URL, DEFAULT_API_BASE, DEFAULT_UPLOAD_BASE);
    }

    public GoogleDriveClient(String user, String password, String tokenUrl, String apiBase, String uploadBase) {
        this.tokenUrl = tokenUrl;
        this.apiBase = apiBase.endsWith("/") ? apiBase.substring(0, apiBase.length() - 1) : apiBase;
        this.uploadBase = uploadBase.endsWith("/") ? uploadBase.substring(0, uploadBase.length() - 1) : uploadBase;
        String rest = user != null && user.startsWith(PREFIX) ? user.substring(PREFIX.length()) : "";
        if ("token".equals(rest)) {
            this.directToken = true;
            this.clientId = "";
            this.clientSecret = "";
        } else {
            this.directToken = false;
            int colon = rest.indexOf(':');
            if (colon >= 0) {
                this.clientId = rest.substring(0, colon).trim();
                this.clientSecret = rest.substring(colon + 1).trim();
            } else {
                this.clientId = rest.trim();
                this.clientSecret = "";
            }
        }
        this.secretToken = password == null ? "" : password.trim();
        this.http = new OkHttpClient.Builder()
                .connectTimeout(CONNECT_SECONDS, TimeUnit.SECONDS)
                .readTimeout(CALL_SECONDS, TimeUnit.SECONDS)
                .writeTimeout(CALL_SECONDS, TimeUnit.SECONDS)
                .callTimeout(CALL_SECONDS, TimeUnit.SECONDS)
                .followRedirects(false)
                .followSslRedirects(false)
                .build();
    }

    private String accessToken() throws IOException {
        if (secretToken.isEmpty()) throw new IOException("请先填写 Google Drive 令牌。");
        if (directToken) return secretToken;
        if (clientId.isEmpty()) throw new IOException("请先填写 Google OAuth Client ID。");
        StringBuilder form = new StringBuilder();
        form.append("grant_type=refresh_token")
                .append("&client_id=").append(urlEnc(clientId))
                .append("&refresh_token=").append(urlEnc(secretToken));
        if (!clientSecret.isEmpty()) {
            form.append("&client_secret=").append(urlEnc(clientSecret));
        }
        Request req = new Request.Builder()
                .url(tokenUrl)
                .header("Accept-Encoding", "identity")
                .header("User-Agent", "MHRelink")
                .post(RequestBody.create(form.toString().getBytes(StandardCharsets.UTF_8), FORM))
                .build();
        try (Response resp = http.newCall(req).execute()) {
            String body = new String(readCapped(resp.body(), MAX_JSON), StandardCharsets.UTF_8);
            if (resp.code() != 200) {
                String err = extractJsonString(body, "error");
                if ("invalid_grant".equals(err)) {
                    throw new IOException("Google 授权令牌已失效（invalid_grant），请重新登录。");
                }
                throw new IOException("Google OAuth 令牌刷新失败（HTTP " + resp.code() + "）。");
            }
            String tok = extractJsonString(body, "access_token");
            if (tok == null || tok.isEmpty()) {
                throw new IOException("Google OAuth 响应缺少 access_token。");
            }
            return tok;
        }
    }

    public void test() throws IOException {
        String token = accessToken();
        String url = apiBase + "/files?pageSize=1&fields=files(id)&spaces=drive";
        getJson(token, url);
    }

    public List<WebDavClient.Item> list(String folder) throws IOException {
        requireFolder(folder);
        String token = accessToken();
        String folderId = resolveFolder(token, folder, false);
        if (folderId == null) return new ArrayList<>();
        String q = "'" + folderId + "' in parents and trashed=false and mimeType!='" + FOLDER_MIME + "'";
        String url = apiBase + "/files?q=" + urlEnc(q)
                + "&fields=files(id,name,modifiedTime,size)&orderBy=modifiedTime%20desc&pageSize=" + MAX_ITEMS
                + "&spaces=drive";
        String body = getJson(token, url);
        List<WebDavClient.Item> items = new ArrayList<>();
        for (String obj : extractJsonObjectsInArray(body, "files")) {
            String name = extractJsonString(obj, "name");
            if (name == null || !isSafeName(name) || !name.toLowerCase(Locale.ROOT).endsWith(".zip")) continue;
            String modRaw = extractJsonString(obj, "modifiedTime");
            long modAt = 0;
            String modDisp = "";
            if (modRaw != null && !modRaw.isEmpty()) {
                try {
                    Instant inst = Instant.parse(modRaw);
                    modAt = inst.toEpochMilli();
                    modDisp = DISPLAY_FMT.format(inst);
                } catch (RuntimeException ignored) {
                    modDisp = modRaw.length() >= 16 ? modRaw.substring(0, 10) + " " + modRaw.substring(11, 16) : modRaw;
                }
            }
            long size = 0;
            String sizeStr = extractJsonString(obj, "size");
            if (sizeStr != null) {
                try { size = Long.parseLong(sizeStr); } catch (NumberFormatException ignored) {}
            }
            items.add(new WebDavClient.Item(name, modDisp, modAt, size));
            if (items.size() >= MAX_ITEMS) break;
        }
        return items;
    }

    public void upload(String folder, String name, byte[] zip) throws IOException {
        requireFolder(folder);
        requireName(name);
        if (zip == null || zip.length == 0) throw new IOException("没有可上传的数据。");
        if (zip.length > MAX_DOWNLOAD) throw new IOException("上传的数据太大（上限 " + MAX_DOWNLOAD + " 字节）。");
        String token = accessToken();
        String folderId = resolveFolder(token, folder, true);
        if (folderId == null) throw new IOException("无法创建 Google Drive 存档目录。");
        if (findChild(token, folderId, name, false) != null) {
            throw new IOException("云端已有同名文件，未覆盖：" + name);
        }

        String boundary = "mhrelink_gdrive_boundary_7f3a9c";
        String meta = "{\"name\":" + jsonQuote(name) + ",\"mimeType\":\"application/zip\",\"parents\":["
                + jsonQuote(folderId) + "]}";
        ByteArrayOutputStream body = new ByteArrayOutputStream(meta.length() + zip.length + 256);
        body.write(("--" + boundary + "\r\nContent-Type: application/json; charset=UTF-8\r\n\r\n"
                + meta + "\r\n--" + boundary + "\r\nContent-Type: application/zip\r\n\r\n")
                .getBytes(StandardCharsets.UTF_8));
        body.write(zip);
        body.write(("\r\n--" + boundary + "--\r\n").getBytes(StandardCharsets.UTF_8));

        Request req = new Request.Builder()
                .url(uploadBase + "/files?uploadType=multipart&fields=id,name,size")
                .header("Authorization", "Bearer " + token)
                .header("Accept-Encoding", "identity")
                .header("User-Agent", "MHRelink")
                .post(RequestBody.create(body.toByteArray(), MediaType.parse("multipart/related; boundary=" + boundary)))
                .build();
        String fileId;
        try (Response resp = http.newCall(req).execute()) {
            String respBody = new String(readCapped(resp.body(), MAX_JSON), StandardCharsets.UTF_8);
            if (resp.code() != 200 && resp.code() != 201) {
                throw httpError("上传", resp.code());
            }
            fileId = extractJsonString(respBody, "id");
            if (fileId == null || fileId.isEmpty()) {
                throw new IOException("Google Drive 上传响应缺少文件 ID。");
            }
        }

        byte[] readBack = getBytes(token, apiBase + "/files/" + urlEnc(fileId) + "?alt=media");
        if (!Arrays.equals(readBack, zip)) {
            throw new IOException("上传后的文件与本地不一致，请刷新列表确认，不要重复上传。");
        }
    }

    public byte[] download(String folder, String name) throws IOException {
        requireFolder(folder);
        requireName(name);
        String token = accessToken();
        String folderId = resolveFolder(token, folder, false);
        if (folderId == null) throw new IOException("Google Drive 云端目录不存在。");
        String fileId = findChild(token, folderId, name, false);
        if (fileId == null) throw new IOException("Google Drive 云端没有这个文件：" + name);
        return getBytes(token, apiBase + "/files/" + urlEnc(fileId) + "?alt=media");
    }

    private String resolveFolder(String token, String folder, boolean create) throws IOException {
        String rootId = create ? ensureFolder(token, "root", ROOT_FOLDER)
                : findChild(token, "root", ROOT_FOLDER, true);
        if (rootId == null) return null;
        return create ? ensureFolder(token, rootId, folder) : findChild(token, rootId, folder, true);
    }

    private String findChild(String token, String parentId, String name, boolean folderOnly) throws IOException {
        String escaped = name.replace("\\", "\\\\").replace("'", "\\'");
        String q = "name='" + escaped + "' and '" + parentId + "' in parents and trashed=false and mimeType"
                + (folderOnly ? "='" : "!='") + FOLDER_MIME + "'";
        String url = apiBase + "/files?q=" + urlEnc(q) + "&fields=files(id,name)&pageSize=1&spaces=drive";
        String body = getJson(token, url);
        List<String> objs = extractJsonObjectsInArray(body, "files");
        if (objs.isEmpty()) return null;
        return extractJsonString(objs.get(0), "id");
    }

    private String ensureFolder(String token, String parentId, String name) throws IOException {
        String existing = findChild(token, parentId, name, true);
        if (existing != null) return existing;
        String meta = "{\"name\":" + jsonQuote(name) + ",\"mimeType\":" + jsonQuote(FOLDER_MIME)
                + ",\"parents\":[" + jsonQuote(parentId) + "]}";
        Request req = new Request.Builder()
                .url(apiBase + "/files?fields=id")
                .header("Authorization", "Bearer " + token)
                .header("Accept-Encoding", "identity")
                .header("User-Agent", "MHRelink")
                .post(RequestBody.create(meta.getBytes(StandardCharsets.UTF_8), JSON))
                .build();
        try (Response resp = http.newCall(req).execute()) {
            String body = new String(readCapped(resp.body(), MAX_JSON), StandardCharsets.UTF_8);
            if (resp.code() != 200 && resp.code() != 201) throw httpError("创建目录", resp.code());
            String id = extractJsonString(body, "id");
            if (id == null || id.isEmpty()) throw new IOException("创建 Google Drive 文件夹失败。");
            return id;
        }
    }

    private String getJson(String token, String url) throws IOException {
        Request req = new Request.Builder()
                .url(HttpUrl.get(url))
                .header("Authorization", "Bearer " + token)
                .header("Accept-Encoding", "identity")
                .header("User-Agent", "MHRelink")
                .get()
                .build();
        try (Response resp = http.newCall(req).execute()) {
            byte[] data = readCapped(resp.body(), MAX_JSON);
            if (resp.code() != 200) throw httpError("请求", resp.code());
            return new String(data, StandardCharsets.UTF_8);
        }
    }

    private byte[] getBytes(String token, String url) throws IOException {
        Request req = new Request.Builder()
                .url(HttpUrl.get(url))
                .header("Authorization", "Bearer " + token)
                .header("Accept-Encoding", "identity")
                .header("User-Agent", "MHRelink")
                .get()
                .build();
        try (Response resp = http.newCall(req).execute()) {
            if (resp.code() != 200) throw httpError("下载", resp.code());
            return readCapped(resp.body(), MAX_DOWNLOAD);
        }
    }

    private static byte[] readCapped(ResponseBody body, int limit) throws IOException {
        if (body == null) return new byte[0];
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[16384];
        int total = 0;
        try (InputStream in = body.byteStream()) {
            int n;
            while ((n = in.read(buf)) >= 0) {
                total += n;
                if (total > limit) throw new IOException("Google Drive 响应超出大小上限。");
                out.write(buf, 0, n);
            }
        }
        return out.toByteArray();
    }

    private static IOException httpError(String what, int code) {
        if (code == 401) return new IOException(what + "失败：Google Drive 授权已过期或无效（401）。");
        if (code == 403) return new IOException(what + "失败：Google Drive 权限不足或配额受限（403）。");
        if (code == 404) return new IOException(what + "失败：Google Drive 资源不存在（404）。");
        return new IOException(what + "失败（HTTP " + code + "）。");
    }

    private static void requireFolder(String folder) throws IOException {
        if (!WebDavClient.FOLDER_MHGU.equals(folder) && !WebDavClient.FOLDER_MHXX.equals(folder)) {
            throw new IOException("云端子文件夹只能是 MHGU 或 MHXX。");
        }
    }

    private static boolean isSafeName(String name) {
        return name != null && !name.isEmpty() && name.length() <= 200
                && !name.contains("/") && !name.contains("\\")
                && !".".equals(name) && !"..".equals(name);
    }

    private static void requireName(String name) throws IOException {
        if (!isSafeName(name)) throw new IOException("云端文件名无效：" + name);
    }

    private static String urlEnc(String s) throws IOException {
        return URLEncoder.encode(s, "UTF-8").replace("+", "%20");
    }

    private static String jsonQuote(String s) {
        StringBuilder out = new StringBuilder(s.length() + 2);
        out.append('"');
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            switch (c) {
                case '"': out.append("\\\""); break;
                case '\\': out.append("\\\\"); break;
                case '\n': out.append("\\n"); break;
                case '\r': out.append("\\r"); break;
                case '\t': out.append("\\t"); break;
                default:
                    if (c < 0x20) out.append(String.format(Locale.US, "\\u%04x", (int) c));
                    else out.append(c);
            }
        }
        out.append('"');
        return out.toString();
    }

    /** Minimal JSON string field extractor (handles escapes and nested quotes). */
    static String extractJsonString(String json, String key) {
        String needle = "\"" + key + "\"";
        int idx = 0;
        while ((idx = json.indexOf(needle, idx)) >= 0) {
            int p = idx + needle.length();
            while (p < json.length() && Character.isWhitespace(json.charAt(p))) p++;
            if (p < json.length() && json.charAt(p) == ':') {
                p++;
                while (p < json.length() && Character.isWhitespace(json.charAt(p))) p++;
                if (p < json.length() && json.charAt(p) == '"') {
                    return readJsonString(json, p);
                }
            }
            idx += needle.length();
        }
        return null;
    }

    static List<String> extractJsonObjectsInArray(String json, String arrayKey) {
        List<String> out = new ArrayList<>();
        String needle = "\"" + arrayKey + "\"";
        int idx = json.indexOf(needle);
        if (idx < 0) return out;
        int p = json.indexOf('[', idx + needle.length());
        if (p < 0) return out;
        p++;
        int depth = 0;
        int objStart = -1;
        boolean inStr = false;
        boolean esc = false;
        for (; p < json.length(); p++) {
            char c = json.charAt(p);
            if (inStr) {
                if (esc) { esc = false; continue; }
                if (c == '\\') { esc = true; continue; }
                if (c == '"') inStr = false;
                continue;
            }
            if (c == '"') { inStr = true; continue; }
            if (c == '{') {
                if (depth == 0) objStart = p;
                depth++;
            } else if (c == '}') {
                depth--;
                if (depth == 0 && objStart >= 0) {
                    out.add(json.substring(objStart, p + 1));
                    objStart = -1;
                }
            } else if (c == ']' && depth == 0) {
                break;
            }
        }
        return out;
    }

    private static String readJsonString(String s, int quotePos) {
        StringBuilder out = new StringBuilder();
        for (int i = quotePos + 1; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '"') return out.toString();
            if (c == '\\' && i + 1 < s.length()) {
                char n = s.charAt(++i);
                switch (n) {
                    case '"': out.append('"'); break;
                    case '\\': out.append('\\'); break;
                    case '/': out.append('/'); break;
                    case 'n': out.append('\n'); break;
                    case 'r': out.append('\r'); break;
                    case 't': out.append('\t'); break;
                    case 'u':
                        if (i + 4 < s.length()) {
                            out.append((char) Integer.parseInt(s.substring(i + 1, i + 5), 16));
                            i += 4;
                        }
                        break;
                    default: out.append(n); break;
                }
            } else {
                out.append(c);
            }
        }
        return out.toString();
    }
}
