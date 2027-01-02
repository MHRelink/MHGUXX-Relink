// SPDX-License-Identifier: MulanPSL-2.0
// Copyright (c) 2026 MEKCCK and NovemLaurant
// Download staging, account persistence and the restore flow follow XTH's cloud save improvements
// (MHGU-Xth 0.2.6): CloudCore, CloudAccount, CloudLayout and CloudSavePrompt.
package io.github.morerokk.mhguxxrelink;

import android.app.*;
import android.content.Intent;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Bundle;
import android.text.InputType;
import android.view.*;
import android.widget.*;
import io.github.mhsave.SaveArchive;
import io.github.mhsave.SaveConverter;
import io.github.mhsave.WebDavClient;
import java.io.*;
import java.util.*;
import java.util.concurrent.*;

public final class CloudActivity extends Activity {
    private final ExecutorService tasks = Executors.newSingleThreadExecutor();
    private CloudFiles files;
    private File home, slot;
    private LinearLayout page;
    private TextView status;
    private String email = "", password = "";
    private boolean busy;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        String path = getIntent().getStringExtra("system");
        home = FilesFolder.get(this);
        if (path == null || home == null) { finish(); return; }
        File target = new File(path);
        if (!target.isAbsolute()) target = new File(home, path);
        // The native menu passes <save dir>/save_0/system: the slot is its parent folder.
        slot = target.getParentFile();
        if (slot == null) { finish(); return; }
        files = new CloudFiles(target, new File(home, "MHGUCloud/archives"));
        getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN |
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
        android.util.DisplayMetrics metrics = getResources().getDisplayMetrics();
        unit = Math.min(metrics.widthPixels/1280f, metrics.heightPixels/720f);
        FrameLayout outside = new FrameLayout(this);
        outside.setBackgroundColor(0xff080e0c);
        LinearLayout frame = column();
        frame.setBackground(panel(0xff101714,0xffdeb243,3));
        frame.setPadding(px(17),px(15),px(17),px(13));
        outside.addView(frame,new FrameLayout.LayoutParams(px(1190),-1,Gravity.CENTER));
        LinearLayout head = row();
        head.setBackgroundColor(0xff23372e);
        head.setPadding(px(20),0,px(16),0);
        head.addView(label("MHGU CLOUD",37),new LinearLayout.LayoutParams(0,-1,1));
        subtitle = label("",19);
        head.addView(subtitle);
        exit = label("关闭",20);
        exit.setBackground(panel(0xff18201f,0xff9aa59d,1));
        exit.setGravity(Gravity.CENTER);
        exit.setOnClickListener(v->onBackPressed());
        head.addView(exit,new LinearLayout.LayoutParams(px(110),px(49)));
        frame.addView(head,-1,px(91));
        line(frame,0xffd4ad49);
        scroller = new ScrollView(this);
        page = column();
        page.setPadding(px(20),px(9),px(20),px(9));
        scroller.addView(page);
        frame.addView(scroller,new LinearLayout.LayoutParams(-1,0,1));
        line(frame,0xff7c8980);
        status = label("",21);
        status.setMaxLines(2);
        status.setPadding(px(18),0,px(18),0);
        frame.addView(status,-1,px(65));
        LinearLayout foot = row();
        foot.setPadding(px(16),0,px(16),0);
        badge(foot,"A","确认"); badge(foot,"B","返回");
        help = label("轻触选项也可操作",18);
        foot.addView(help);
        frame.addView(foot,-1,px(50));
        setContentView(outside);
        menu();
        String[] account = CloudAccount.load(this);
        if (account != null) {
            email = account[0];
            password = account[1];
        } else {
            email = CloudAccount.legacyUser(this);
            password = "";
            if (!email.isEmpty()) status.setText("请在连接设置重新输入应用密码");
        }
    }

    private float unit;
    private TextView subtitle,exit,help;
    private ScrollView scroller;
    private Runnable back,refresh;
    private final List<View> choices = new ArrayList<>();
    private int selected, split, homeSlot, stick;
    private long lastMove;

    private int px(int n) { return Math.max(1,Math.round(n*unit)); }
    private LinearLayout row() {
        LinearLayout v = new LinearLayout(this);
        v.setGravity(Gravity.CENTER_VERTICAL);
        return v;
    }
    private LinearLayout column() {
        LinearLayout v = new LinearLayout(this);
        v.setOrientation(LinearLayout.VERTICAL);
        return v;
    }
    private TextView label(String text,int size) {
        TextView v = new TextView(this);
        v.setTextColor(0xfffaf9f4);
        v.setTextSize(android.util.TypedValue.COMPLEX_UNIT_PX,px(size));
        v.setText(text); v.setGravity(Gravity.CENTER_VERTICAL);
        v.setIncludeFontPadding(false);
        return v;
    }
    private GradientDrawable panel(int fill,int border,int width) {
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(fill); bg.setStroke(px(width),border);
        return bg;
    }
    private void line(LinearLayout v,int color) {
        View rule = new View(this);
        rule.setBackgroundColor(color);
        v.addView(rule,-1,px(2));
    }
    private void badge(LinearLayout parent,String key,String caption) {
        TextView b = label(key,19);
        b.setTextColor(0xff101714);
        b.setGravity(Gravity.CENTER);
        b.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        GradientDrawable bg = panel(0xfff8f5e8,0xff827b62,2);
        bg.setShape(GradientDrawable.OVAL);
        b.setBackground(bg);
        parent.addView(b,px(28),px(28));
        TextView t = label(caption,18);
        t.setPadding(px(9),0,px(48),0);
        parent.addView(t);
    }
    private void screen(String title,Runnable parent) {
        page.removeAllViews();
        choices.clear(); selected=0; split=0; back=parent; refresh=null;
        exit.setText(parent==null?"关闭":"返回");
        subtitle.setText("Android  ·  MHRelink 3.1.0  ·  MulanPSL-2.0      ");
        help.setText("轻触选项也可操作");
        status.setText("");
        scroller.scrollTo(0,0);
        if (!title.isEmpty()) heading(page,title);
    }
    private void heading(LinearLayout box,String title) {
        TextView h = label(title,24);
        h.setPadding(px(5),0,0,0);
        box.addView(h,-1,px(60));
    }
    private void track(View v) {
        int index=choices.size();
        choices.add(v);
        v.setFocusable(false);
        v.setSelected(index==0);
    }
    private void choose(int index, boolean reveal) {
        if (index<0 || index>=choices.size()) return;
        choices.get(selected).setSelected(false);
        selected=index;
        View v = choices.get(selected);
        v.setSelected(true);
        if (split!=0) homeSlot=index;
        if (reveal) v.requestRectangleOnScreen(new android.graphics.Rect(0,0,v.getWidth(),v.getHeight()),true);
    }
    private void tile(LinearLayout box,String title,String description,Runnable action) {
        LinearLayout v=column();
        v.setGravity(Gravity.CENTER_VERTICAL);
        v.setPadding(px(24),0,px(20),0);
        StateListDrawable bg=new StateListDrawable();
        bg.addState(new int[]{android.R.attr.state_selected},panel(0xff362b1d,0xffefb432,3));
        bg.addState(new int[]{android.R.attr.state_pressed},panel(0xff45341e,0xffefb432,3));
        bg.addState(new int[0],panel(0xff0f1412,0xffa4a591,1));
        v.setBackground(bg);
        TextView t = label(title,26);
        t.setSingleLine(); t.setEllipsize(android.text.TextUtils.TruncateAt.MIDDLE);
        v.addView(t,-1,-2);
        if (!description.isEmpty()) {
            TextView desc=label(description,18);
            desc.setPadding(0,px(4),0,0);
            desc.setSingleLine();
            v.addView(desc,-1,-2);
        }
        int index=choices.size();
        track(v);
        v.setOnClickListener(view->{
            if (busy) return;
            choose(index,false);
            action.run();
        });
        LinearLayout.LayoutParams p=new LinearLayout.LayoutParams(-1,px(description.isEmpty()?76:90));
        p.setMargins(px(4),px(5),px(4),px(9));
        box.addView(v,p);
    }
    private void button(String title,Runnable action) { tile(page,title,"",action); }
    private void menu() {
        screen("",null);
        LinearLayout grid=row(), left=column(), right=column();
        grid.setGravity(Gravity.TOP);
        grid.addView(left,new LinearLayout.LayoutParams(0,-2,63));
        grid.addView(new View(this),px(30),1);
        grid.addView(right,new LinearLayout.LayoutParams(0,-2,37));
        page.addView(grid);
        heading(left,"选择云存档来源");
        tile(left,"MHGU","/MH存档/MHGU",()->list("MHGU"));
        tile(left,"MHXX","/MH存档/MHXX",()->list("MHXX"));
        tile(left,"本地存档","下载与备份",this::local);
        tile(left,"云存档恢复", CloudCore.hasPending(home) ? "已暂存 · 重启后应用"
            : CloudCore.latestFailureNote(home) != null ? "上次恢复被拒绝 · 查看记录" : "下载暂存与恢复记录", this::recover);
        split=choices.size();
        heading(right,"存档操作");
        tile(right,"备份与上传",isGDrive() ? "上传至 Google Drive" : "上传至坚果云端",this::backupOptions);
        tile(right,"连接设置","",this::settings);
        tile(right,"使用说明","",()->guide(this::menu));
        tile(right,"返回游戏","",this::leave);
        choose(homeSlot,false);
    }
    // Leaving with a staged save: remind that it is not applied yet and that a later game save refuses the restore.
    private void leave() {
        if (!CloudCore.hasPending(home)) { finish(); return; }
        screen("有暂存的云存档",this::menu);
        prose("还有一个已下载的云存档没有应用。现在返回游戏不会替换存档；如果之后游戏又保存过，下次启动时恢复会被拒绝。\n\n"
            +"建议先选择“重启并应用”，重启会关闭当前游戏（未保存的进度不会保留）。");
        button("重启并应用",this::restartApp);
        button("仍然返回游戏",this::finish);
        button("返回云菜单",this::menu);
    }
    private void backupOptions() {
        screen("备份与上传",this::menu);
        button("返回",this::menu);
        button("备份到本地",()->backup(false));
        tile(page,"备份并上传",isGDrive() ? "上传至 Google Drive" : "上传至坚果云端",()->backup(true));
    }
    private void prose(String text) {
        TextView v=label(text,23);
        v.setLineSpacing(px(6),1);
        v.setPadding(px(6),px(8),px(6),px(20));
        page.addView(v);
    }
    private void guide(Runnable parent) {
        screen("首次配置云存档",parent);
        prose("【坚果云 JianguoYun】\n"
            +"1   登录坚果云网页版，打开账户信息 → 安全选项 → 第三方应用管理，添加 MHGU CLOUD 并生成应用密码，在连接设置填写邮箱和应用密码。\n\n"
            +"【Google Drive（谷歌网盘）】\n"
            +"2   在连接设置切换云盘为 Google Drive：标识填 gdrive:<ClientID>[:<Secret>]（配合 Refresh Token）或填 gdrive:token（配合临时 Access Token），并在令牌栏填入对应令牌。\n\n"
            +"【通用说明】\n"
            +"3   上传至 /MH存档/MHGU。从 /MH存档/MHXX 下载会使用当前 MHGU 存档转换。\n\n"
            +"4   请先在本机建立存档。下载会先校验并暂存到 MHGUCloud/pending，当前存档不会改动；回到标题界面后选择“重启并应用”。重启时会先自动备份当前存档到 MHGUCloud/backups，再替换三个角色槽（system 与 system_backup）。若下载后游戏又保存过，恢复会被拒绝，以保护最新进度。\n\n"
            +"5   本地归档保存在所选文件夹的 MHGUCloud/archives，备份到本地、仅下载和备份并上传都会在这里留下 ZIP。");
        button("连接设置",this::settings);
        button("返回",parent);
    }
    private void input(String title,boolean secret) {
        EditText field=new EditText(this);
        field.setSingleLine();
        field.setInputType(InputType.TYPE_CLASS_TEXT|InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS|
            InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD);
        field.setText(secret?password:email);
        field.setSelection(field.length());
        field.setSaveEnabled(false);
        AlertDialog dialog=new AlertDialog.Builder(this).setTitle(title).setView(field)
            .setNegativeButton("取消",null).setPositiveButton("确定",(v,i)->{
                String value=field.getText().toString().trim();
                if (secret) password=value; else email=value;
                settings(); choose(secret?1:0,false);
            }).create();
        dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE);
        dialog.show(); field.requestFocus();
    }
    private boolean persist() {
        if (CloudAccount.enableSavePrompt(this, email, password)) return true;
        status.setText(email.trim().isEmpty() || password.isEmpty()
            ? "请先在连接设置填写邮箱和应用密码" : "凭据未保存，请重试");
        return false;
    }
    // Keep the account for the auto cloud save prompt: after every explicit action (and when leaving the page).
    // Empty or unfinished fields never erase a saved account (CloudAccount.enableSavePrompt refuses them).
    private void rememberAccount() {
        String user = email == null ? "" : email.trim();
        if (!user.isEmpty() && password != null && !password.isEmpty())
            CloudAccount.enableSavePrompt(this, user, password);
    }
    private boolean isGDrive() {
        return email != null && email.trim().startsWith("gdrive:");
    }
    private void settings() {
        screen("连接设置",this::menu);
        final boolean gd = isGDrive();
        tile(page,"云盘服务", gd ? "Google Drive（点击切换为坚果云）" : "坚果云 JianguoYun（点击切换为 Google Drive）", ()->{
            if (gd) {
                email = "";
                password = "";
            } else {
                email = "gdrive:token";
                password = "";
            }
            settings();
        });
        if (gd) {
            tile(page,"Google Drive 标识", email.isEmpty() ? "gdrive:<ClientID>[:<Secret>] 或 gdrive:token" : email,
                ()->input("Google Drive 标识（gdrive:...）",false));
            tile(page,"OAuth Token（可见）", password.isEmpty() ? "点击输入 Refresh Token 或 Access Token" : password,
                ()->input("OAuth Token（可见）",true));
        } else {
            tile(page,"坚果云邮箱",email.isEmpty()?"点击输入":email,()->input("坚果云邮箱",false));
            tile(page,"应用密码（可见）",password.isEmpty()?"点击输入第三方应用密码":password,()->input("应用密码（可见）",true));
        }
        button("测试连接",()->{
            if (configured() && persist()) {
                final WebDavClient dav=client();
                final String okMsg = isGDrive() ? "Google Drive 连接成功" : "坚果云连接成功";
                run(()->{ dav.test(); return okMsg; },status::setText);
            }
        });
        button("配置教程",()->guide(this::settings));
        button("保存并返回",()->{ if(persist()) menu(); });
        status.setText("固定目录  /MH存档/MHGU、/MH存档/MHXX     ·     恢复前自动备份原档");
    }
    private boolean configured() {
        if (!email.isEmpty() && !password.isEmpty()) return true;
        status.setText("请先在连接设置填写邮箱和应用密码");
        return false;
    }
    private WebDavClient client() { return new WebDavClient(email.trim(),password); }

    interface Done<T> { void accept(T result); }
    private <T> void run(Callable<T> job, Done<T> done) {
        if (busy) return;
        rememberAccount();
        busy = true;
        status.setText("正在处理，请稍候…");
        tasks.submit(()->{
            try {
                T result = job.call();
                runOnUiThread(()->{
                    busy = false;
                    if (!isDestroyed() && !isFinishing()) { status.setText(""); done.accept(result); }
                });
            } catch (Exception e) {
                runOnUiThread(()->{ busy = false; status.setText("操作失败 · "+e.getMessage()); });
            }
        });
    }
    private void backup(boolean upload) {
        if (upload && !configured()) return;
        final WebDavClient dav = upload ? client() : null;
        run(()->{
            File file = files.snapshot("MHGU", files.current());
            // Local snapshot name stays as before; the cloud copy uses the unified Relink_ prefix.
            if (upload) dav.upload("MHGU", CloudNames.upload("MHGU"), CloudFiles.read(file));
            return upload ? "已备份、上传并回读校验" : "已备份到本地";
        },status::setText);
    }
    private void list(String folder) {
        if (!configured()) { settings(); return; }
        final WebDavClient dav=client();
        run(()->dav.list(folder),items->cloudList(folder,items,0));
        status.setText("正在读取云存档…");
    }
    private void cloudList(String folder,List<WebDavClient.Item> items,int focus) {
        screen(folder+" 云存档     ·     "+items.size()+" 个",this::menu);
        refresh=()->list(folder);
        help.setText("X 刷新      L / R 翻页      轻触选项也可操作");
        if (items.isEmpty()) prose("当前列表为空");
        for (WebDavClient.Item item : items) {
            int index=choices.size();
            String date=item.modifiedAt>0?new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm",Locale.CHINA)
                .format(new Date(item.modifiedAt)):"日期未知";
            tile(page,item.name,"上传日期："+date,()->{
                Runnable parent=()->cloudList(folder,items,index);
                screen(item.name,parent);
                button("返回",parent);
                tile(page,"下载并覆盖",folder.equals("MHXX")?"转换为 MHGU 后暂存，重启后替换":"先校验并暂存，重启后替换三个角色槽",
                    ()->confirm(item.name,parent,()->download(folder,item,true)));
                tile(page,"仅下载","保存在本地存档，不覆盖游戏进度",()->download(folder,item,false));
            });
        }
        button("刷新",refresh);
        status.setText("/MH存档/"+folder+"     ·     共 "+items.size()+" 个存档");
        if (focus>0) {
            View marker=choices.get(focus);
            marker.post(()->{ if(choices.contains(marker)) choose(focus,true); });
        }
    }
    private void download(String folder,WebDavClient.Item item,boolean apply) {
        final WebDavClient dav=client();
        run(()->{
            if (!apply) return files.download(folder,dav.download(folder,item.name));
            // A download is staged, never written over the live save here: CloudCore keeps a journal and applies it
            // on the next start (MHGUActivity.onCreate), refusing if the game saved in the meantime.
            File pending=CloudCore.download(home,slot,folder,item.name,dav);
            // Keep a copy in the local archives as before; the pending transaction is what will be applied.
            try { files.snapshot("from_"+folder,CloudFiles.read(pending)); }
            catch (IOException e) { android.util.Log.w("MHGU","cloud: downloaded save not kept in local archives: "+e.getMessage()); }
            return pending;
        },file->{
            if (apply) staged();
            else { local(); status.setText("下载与校验完成，未改动游戏存档"); }
        });
        status.setText("正在下载并校验…");
    }
    // Validates a local archive (converting an MHXX save with the current MHGU save) and stages it for the next start.
    private void stageLocal(File archive) throws IOException {
        byte[] data=SaveArchive.extractRaw(CloudFiles.read(archive));
        boolean xx=data.length==SaveConverter.SIZE_MHXX;
        CloudFiles.check(data,xx);
        if (xx) data=SaveConverter.toSwitch(data,files.current());
        CloudFiles.check(data,false);
        CloudCore.stage(home,slot,data);
    }
    private void local() {
        screen("本地存档",this::menu);
        refresh=this::local;
        help.setText("X 刷新      L / R 翻页      轻触选项也可操作");
        File[] items=files.library.listFiles(f->f.isFile() && CloudNames.isArchive(f.getName()));
        if (items==null || items.length==0) {
            prose("尚无已下载或备份的存档");
            button("备份到本地",()->backup(false));
            return;
        }
        Arrays.sort(items,(a,b)->Long.compare(b.lastModified(),a.lastModified()));
        for (File f:items) {
            String date=new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm",Locale.CHINA).format(new Date(f.lastModified()));
            tile(page,f.getName(),date,()->localActions(f));
        }
        status.setText("共 "+items.length+" 个本地存档");
    }
    private void localActions(File f) {
        screen(f.getName(),this::local);
        button("返回",this::local);
        tile(page,"删除存档","只删除此本地 ZIP",()->{
            screen("确认删除",()->localActions(f));
            prose(f.getName());
            button("返回",()->localActions(f));
            button("确认删除",()->{
                if (f.delete()) { local(); status.setText("已删除本地 ZIP"); }
                else status.setText("删除失败");
            });
        });
        tile(page,"覆盖本地存档","先校验并暂存，重启后替换三个角色槽",()->confirm(f.getName(),()->localActions(f),()->
            run(()->{ stageLocal(f);return true; },ignored->staged())));
    }
    private void confirm(String name,Runnable parent,Runnable action) {
        screen("确认恢复存档",parent);
        prose("三个角色槽会在应用时整体替换。\n"+
            "存档会先校验并暂存，当前存档不会改动；重启应用时自动备份当前存档到 MHGUCloud/backups，再写入 system 和 system_backup。\n"+
            "如果暂存之后游戏又保存过，恢复会被拒绝，以保护最新进度。\n\n"+name);
        button("返回",parent);
        button("校验并暂存",action);
    }
    private void staged() {
        screen("云存档已暂存",this::menu);
        prose("存档已校验并暂存，当前游戏存档尚未改动。\n\n"
            +"重启会关闭当前游戏（未保存的进度不会保留）。请先回到标题界面，再选择“重启并应用”：重启时会先自动备份当前存档到 MHGUCloud/backups，然后替换 system 和 system_backup。\n\n"
            +"如果暂存之后游戏又保存过，恢复会被拒绝，以保护最新进度；拒绝原因会记录在“云存档恢复”页面。");
        button("重启并应用",this::restartApp);
        button("返回云菜单",this::menu);
    }
    private void recover() {
        screen("云存档恢复",this::menu);
        if (CloudCore.hasPending(home)) {
            prose("有一个已下载的云存档等待应用，当前存档尚未改动。\n\n"
                +"选择“重启并应用”：重启会关闭当前游戏（未保存的进度不会保留），先把当前存档备份到 MHGUCloud/backups，再替换 system 和 system_backup。若暂存之后游戏又保存过，恢复会被拒绝，以保护最新进度。");
            button("重启并应用",this::restartApp);
        } else {
            prose("没有等待应用的云存档。\n\n从云端选择“下载并覆盖”，或覆盖本地存档时，存档会先校验并暂存到这里，重启应用后生效。");
        }
        String failure=CloudCore.latestFailureNote(home);
        if (failure!=null) {
            prose("上一次暂存恢复未执行（为保护当前存档）：\n"+failure+"\n\n记录保存在 MHGUCloud/pending 的 failed-*.txt，可手动删除。");
        }
        button("返回",this::menu);
    }
    // Restarts the app (RestartActivity lives in its own process): MHGUActivity.onCreate then applies the staged save
    // before the runtime opens the save folder.
    private void restartApp() {
        if (busy) return;
        if (!CloudCore.hasPending(home)) { status.setText("没有等待应用的云存档"); return; }
        try {
            Intent i=new Intent(this,RestartActivity.class);
            i.putExtra("pid",android.os.Process.myPid());
            i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK|Intent.FLAG_ACTIVITY_NO_ANIMATION);
            startActivity(i);
        } catch (Exception e) {
            status.setText("无法自动重启，请手动关闭并重新打开应用以应用存档");
        }
    }
    private void move(int dx,int dy) {
        if (busy || choices.isEmpty()) return;
        if (split!=0 && dx!=0) {
            int i=selected<split ? split+selected : Math.min(selected-split,split-1);
            choose(i,true);
        } else if (dy!=0) {
            int first=split>0 && selected>=split ? split:0;
            int count=split>0 && first==0 ? split:choices.size()-first;
            choose(first+Math.floorMod(selected-first+dy,count),true);
        }
    }
    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        int k=event.getKeyCode();
        boolean down=event.getAction()==KeyEvent.ACTION_DOWN;
        boolean once=down && event.getRepeatCount()==0;
        switch (k) {
            case KeyEvent.KEYCODE_DPAD_UP: if (down) move(0,-1); return true;
            case KeyEvent.KEYCODE_DPAD_DOWN: if (down) move(0,1); return true;
            case KeyEvent.KEYCODE_DPAD_LEFT: if (down) move(-1,0); return true;
            case KeyEvent.KEYCODE_DPAD_RIGHT: if (down) move(1,0); return true;
            case KeyEvent.KEYCODE_BUTTON_A: case KeyEvent.KEYCODE_ENTER: case KeyEvent.KEYCODE_DPAD_CENTER:
                if (once && !busy && !choices.isEmpty()) choices.get(selected).performClick();
                return true;
            case KeyEvent.KEYCODE_BUTTON_B: case KeyEvent.KEYCODE_ESCAPE:
                if (once) onBackPressed(); return true;
            case KeyEvent.KEYCODE_BUTTON_X:
                if (once && !busy && refresh!=null) refresh.run(); return true;
            case KeyEvent.KEYCODE_BUTTON_L1: case KeyEvent.KEYCODE_BUTTON_R1:
                if (once && !busy && split==0 && !choices.isEmpty())
                    choose(Math.max(0,Math.min(choices.size()-1,selected+(k==KeyEvent.KEYCODE_BUTTON_L1?-4:4))),true);
                return true;
            default: return super.dispatchKeyEvent(event);
        }
    }
    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (event.isFromSource(InputDevice.SOURCE_JOYSTICK) && event.getAction()==MotionEvent.ACTION_MOVE) {
            float x=event.getAxisValue(MotionEvent.AXIS_HAT_X), y=event.getAxisValue(MotionEvent.AXIS_HAT_Y);
            if (x==0 && y==0) { x=event.getAxisValue(MotionEvent.AXIS_X); y=event.getAxisValue(MotionEvent.AXIS_Y); }
            int dir=Math.max(Math.abs(x),Math.abs(y))<0.6f ? 0 :
                    Math.abs(x)>Math.abs(y) ? (x>0?1:-1) : (y>0?2:-2);
            if (dir!=0 && (dir!=stick || (Math.abs(dir)==2 && event.getEventTime()-lastMove>220))) {
                lastMove=event.getEventTime();
                move(Math.abs(dir)==1?dir:0,dir/2);
            }
            stick=dir; return true;
        }
        return super.dispatchGenericMotionEvent(event);
    }
    @Override public void onBackPressed() {
        if (busy) return;
        if (back==null) finish(); else back.run();
    }
    @Override protected void onPause() {
        rememberAccount();
        super.onPause();
    }
    @Override protected void onDestroy() {
        tasks.shutdownNow();
        super.onDestroy();
    }
}
