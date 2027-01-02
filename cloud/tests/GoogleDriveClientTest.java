// SPDX-License-Identifier: MulanPSL-2.0
// Copyright (c) 2026 MEKCCK, MHRelink, and Contributors
import io.github.mhsave.GoogleDriveClient;
import io.github.mhsave.WebDavClient;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.URLDecoder;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Offline loopback mock-server test for Android's {@link GoogleDriveClient} and {@link WebDavClient} dispatch. */
public final class GoogleDriveClientTest {
    public static void main(String[] args) throws Exception {
        if (!GoogleDriveClient.isGDriveUser("gdrive:token") || GoogleDriveClient.isGDriveUser("user@example.com")) {
            throw new AssertionError("prefix detection failed");
        }
        Map<String, String> folders = new HashMap<>(); // "parent|name" -> id
        Map<String, byte[]> fileBytes = new HashMap<>(); // id -> bytes
        Map<String, String> fileParent = new HashMap<>();
        Map<String, String> fileName = new HashMap<>();
        int[] seq = {0};

        try (ServerSocket server = new ServerSocket(0, 16, InetAddress.getByName("127.0.0.1"))) {
            int port = server.getLocalPort();
            Thread thread = new Thread(() -> {
                while (!server.isClosed()) {
                    try (Socket sock = server.accept()) {
                        handle(sock, folders, fileBytes, fileParent, fileName, seq);
                    } catch (IOException ignored) {
                        break;
                    }
                }
            });
            thread.setDaemon(true);
            thread.start();

            String base = "http://127.0.0.1:" + port;
            GoogleDriveClient client = new GoogleDriveClient(
                    "gdrive:cid-1:sec-1", "1//refresh-tok",
                    base + "/token", base + "/drive/v3", base + "/upload/drive/v3");

            client.test();
            if (!client.list("MHGU").isEmpty()) throw new AssertionError("expected empty initial list");

            byte[] fakeZip = new byte[] {0x50, 0x4B, 0x03, 0x04, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18};
            client.upload("MHGU", "Relink_MHGU_100.zip", fakeZip);

            boolean duplicateRejected = false;
            try {
                client.upload("MHGU", "Relink_MHGU_100.zip", fakeZip);
            } catch (IOException expected) {
                duplicateRejected = true;
            }
            if (!duplicateRejected) throw new AssertionError("duplicate upload must be refused");

            List<WebDavClient.Item> listed = client.list("MHGU");
            if (listed.size() != 1 || !"Relink_MHGU_100.zip".equals(listed.get(0).name)) {
                throw new AssertionError("unexpected list result: " + listed.size());
            }

            byte[] downloaded = client.download("MHGU", "Relink_MHGU_100.zip");
            if (!Arrays.equals(downloaded, fakeZip)) throw new AssertionError("download bytes mismatch");
        }
        System.out.println("GoogleDriveClientTest: OK (test, list, upload+readback, duplicate-refusal, download)");
    }

    private static void handle(Socket sock, Map<String, String> folders, Map<String, byte[]> fileBytes,
                               Map<String, String> fileParent, Map<String, String> fileName, int[] seq)
            throws IOException {
        InputStream in = sock.getInputStream();
        ByteArrayOutputStream raw = new ByteArrayOutputStream();
        byte[] buf = new byte[4096];
        int headerEnd = -1;
        int contentLen = 0;
        while (true) {
            int n = in.read(buf);
            if (n <= 0) break;
            raw.write(buf, 0, n);
            byte[] arr = raw.toByteArray();
            if (headerEnd < 0) {
                headerEnd = indexOf(arr, "\r\n\r\n".getBytes(StandardCharsets.US_ASCII), 0);
                if (headerEnd >= 0) {
                    String hdr = new String(arr, 0, headerEnd, StandardCharsets.ISO_8859_1);
                    for (String line : hdr.split("\r\n")) {
                        int c = line.indexOf(':');
                        if (c > 0 && line.substring(0, c).trim().equalsIgnoreCase("content-length")) {
                            contentLen = Integer.parseInt(line.substring(c + 1).trim());
                        }
                    }
                    headerEnd += 4;
                }
            }
            if (headerEnd >= 0 && arr.length >= headerEnd + contentLen) break;
        }
        if (headerEnd < 0) return;
        byte[] all = raw.toByteArray();
        String hdr = new String(all, 0, headerEnd - 4, StandardCharsets.ISO_8859_1);
        byte[] body = Arrays.copyOfRange(all, headerEnd, Math.min(all.length, headerEnd + contentLen));
        String first = hdr.split("\r\n")[0];
        String[] parts = first.split(" ");
        String method = parts[0];
        String path = parts[1];

        String status = "200 OK";
        String ctype = "application/json";
        byte[] respBody;

        if ("POST".equals(method) && "/token".equals(path)) {
            respBody = "{\"access_token\":\"tok_fresh\"}".getBytes(StandardCharsets.UTF_8);
        } else if ("GET".equals(method) && path.startsWith("/drive/v3/files?")) {
            String q = "";
            int qi = path.indexOf("q=");
            if (qi >= 0) {
                int amp = path.indexOf('&', qi);
                String qEnc = amp >= 0 ? path.substring(qi + 2, amp) : path.substring(qi + 2);
                q = URLDecoder.decode(qEnc, "UTF-8");
            }
            StringBuilder sb = new StringBuilder("{\"files\":[");
            boolean firstItem = true;
            if (q.contains("mimeType='application/vnd.google-apps.folder'")) {
                for (Map.Entry<String, String> e : folders.entrySet()) {
                    String[] pn = e.getKey().split("\\|", 2);
                    if (q.contains("'" + pn[0] + "' in parents") && q.contains("name='" + pn[1] + "'")) {
                        if (!firstItem) sb.append(',');
                        firstItem = false;
                        sb.append("{\"id\":\"").append(e.getValue()).append("\",\"name\":\"").append(pn[1]).append("\"}");
                    }
                }
            } else if (!q.isEmpty()) {
                for (String id : fileBytes.keySet()) {
                    String p = fileParent.get(id);
                    String n = fileName.get(id);
                    boolean pOk = q.contains("'" + p + "' in parents");
                    boolean nOk = !q.contains("name='") || q.contains("name='" + n + "'");
                    if (pOk && nOk) {
                        if (!firstItem) sb.append(',');
                        firstItem = false;
                        sb.append("{\"id\":\"").append(id).append("\",\"name\":\"").append(n)
                                .append("\",\"modifiedTime\":\"2027-01-02T12:34:56Z\",\"size\":\"")
                                .append(fileBytes.get(id).length).append("\"}");
                    }
                }
            }
            sb.append("]}");
            respBody = sb.toString().getBytes(StandardCharsets.UTF_8);
        } else if ("POST".equals(method) && path.startsWith("/drive/v3/files")) {
            String s = new String(body, StandardCharsets.UTF_8);
            String name = extractStr(s, "name");
            String parent = extractFirstArrayStr(s, "parents");
            String id = "folder_" + (++seq[0]);
            folders.put(parent + "|" + name, id);
            respBody = ("{\"id\":\"" + id + "\"}").getBytes(StandardCharsets.UTF_8);
        } else if ("POST".equals(method) && path.startsWith("/upload/drive/v3/files")) {
            byte[] sep = "--mhrelink_gdrive_boundary_7f3a9c".getBytes(StandardCharsets.US_ASCII);
            int p1 = indexOf(body, sep, 0) + sep.length;
            int p2 = indexOf(body, sep, p1);
            int p3 = indexOf(body, sep, p2 + sep.length);
            byte[] metaPart = Arrays.copyOfRange(body, p1, p2);
            int mOff = indexOf(metaPart, "\r\n\r\n".getBytes(StandardCharsets.US_ASCII), 0) + 4;
            String meta = new String(metaPart, mOff, metaPart.length - mOff - 2, StandardCharsets.UTF_8);
            String name = extractStr(meta, "name");
            String parent = extractFirstArrayStr(meta, "parents");

            byte[] zipPart = Arrays.copyOfRange(body, p2 + sep.length, p3);
            int zOff = indexOf(zipPart, "\r\n\r\n".getBytes(StandardCharsets.US_ASCII), 0) + 4;
            byte[] zip = Arrays.copyOfRange(zipPart, zOff, zipPart.length - 2);
            String id = "file_" + (++seq[0]);
            fileBytes.put(id, zip);
            fileParent.put(id, parent);
            fileName.put(id, name);
            respBody = ("{\"id\":\"" + id + "\",\"name\":\"" + name + "\",\"size\":\"" + zip.length + "\"}")
                    .getBytes(StandardCharsets.UTF_8);
        } else if ("GET".equals(method) && path.startsWith("/drive/v3/files/") && path.contains("alt=media")) {
            String id = path.substring("/drive/v3/files/".length()).split("\\?")[0];
            byte[] data = fileBytes.get(id);
            if (data != null) {
                ctype = "application/zip";
                respBody = data;
            } else {
                status = "404 Not Found";
                respBody = "{}".getBytes(StandardCharsets.UTF_8);
            }
        } else {
            status = "404 Not Found";
            respBody = "{}".getBytes(StandardCharsets.UTF_8);
        }

        OutputStream out = sock.getOutputStream();
        out.write(("HTTP/1.1 " + status + "\r\nContent-Type: " + ctype + "\r\nContent-Length: " + respBody.length
                + "\r\nConnection: close\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
        out.write(respBody);
        out.flush();
    }

    private static int indexOf(byte[] hay, byte[] needle, int from) {
        outer:
        for (int i = from; i <= hay.length - needle.length; i++) {
            for (int j = 0; j < needle.length; j++) {
                if (hay[i + j] != needle[j]) continue outer;
            }
            return i;
        }
        return -1;
    }

    private static String extractStr(String json, String key) {
        String k = "\"" + key + "\":\"";
        int i = json.indexOf(k);
        if (i < 0) return "";
        int end = json.indexOf('"', i + k.length());
        return end < 0 ? "" : json.substring(i + k.length(), end);
    }

    private static String extractFirstArrayStr(String json, String key) {
        String k = "\"" + key + "\":[\"";
        int i = json.indexOf(k);
        if (i < 0) return "root";
        int end = json.indexOf('"', i + k.length());
        return end < 0 ? "root" : json.substring(i + k.length(), end);
    }
}
