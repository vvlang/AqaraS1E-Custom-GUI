#!/usr/bin/env python3
"""
patch_index_rsd.py — 幂等将 8080 后台 index.html 升级为纯 StandByRSD 风格：
  1. 注入 StandByRSD Classic Dark / Night Red CSS 主题与顶部主题切换按钮
  2. 将「🖼️ 待机画面与模板」内嵌为原生 Tab（无需跳转独立页面）
  3. 隐藏旧引擎已失效的空转卡片与表单项（保留 DOM 节点避免旧 JS 报错），
     同时保留已由 standby_rsd 原生接管的 RESTful 屏幕通知/门铃抓拍与 4 位 PIN 密码锁
"""

import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CSS_PATH = os.path.join(HERE, "..", "src", "standby", "rsd_web_theme.css")

STANDBY_TAB_HTML = """<!-- RSD-STANDBY-TAB-BEGIN -->
<div id="tab-standby" class="tab-content">
  <div class="glass-card" style="margin-bottom:20px;">
    <div class="card-title">
      <span>🖼️ 选择待机画面模板</span>
      <span class="slot-badge">保存后 1 秒内屏幕自动热切换</span>
    </div>
    <div id="rsdTplGrid" style="display:grid;grid-template-columns:repeat(auto-fill,minmax(160px,1fr));gap:12px;">
      <div class="relay-item rsd-tpl-card" data-tpl="0" style="cursor:pointer;">
        <div class="relay-icon">🌍</div>
        <div class="relay-name">世界地图</div>
        <div class="relay-status">点阵地图 + 实时晨昏线</div>
      </div>
      <div class="relay-item rsd-tpl-card" data-tpl="1" style="cursor:pointer;">
        <div class="relay-icon">🏞️</div>
        <div class="relay-name">自定义照片</div>
        <div class="relay-status">全屏壁纸 + 悬浮时间天气</div>
      </div>
      <div class="relay-item rsd-tpl-card" data-tpl="2" style="cursor:pointer;">
        <div class="relay-icon">🕒</div>
        <div class="relay-name">数字时钟</div>
        <div class="relay-status">StandBy 极简大字时钟</div>
      </div>
      <div class="relay-item rsd-tpl-card" data-tpl="3" style="cursor:pointer;">
        <div class="relay-icon">⏱️</div>
        <div class="relay-name">方形表盘</div>
        <div class="relay-status">经典 30FPS 指针表盘</div>
      </div>
      <div class="relay-item rsd-tpl-card" data-tpl="4" style="cursor:pointer;">
        <div class="relay-icon">📅</div>
        <div class="relay-name">时钟日历</div>
        <div class="relay-status">表盘+日期+温度+3路开关</div>
      </div>
    </div>
  </div>

  <div class="pages-grid" style="margin-bottom:20px;">
    <div class="glass-card">
      <div class="card-title"><span>📤 自定义待机照片（自动 480×480 裁剪）</span></div>
      <div style="display:flex;gap:16px;align-items:center;flex-wrap:wrap;">
        <div style="width:140px;height:140px;border-radius:18px;border:1px solid var(--border-card);background:#000;overflow:hidden;display:flex;align-items:center;justify-content:center;color:var(--text-muted);font-size:12px;">
          <canvas id="rsdCropCanvas" width="480" height="480" style="display:none;width:100%;height:100%;object-fit:cover;"></canvas>
          <span id="rsdPhotoPh">未选择新照片</span>
        </div>
        <div style="flex:1;min-width:200px;">
          <input type="file" id="rsdPhotoInput" accept="image/jpeg,image/png,image/webp" class="form-input" style="margin-bottom:10px;">
          <div style="font-size:12px;color:var(--text-secondary);margin-bottom:12px;">浏览器自动居中裁剪压缩为 480×480 JPEG（~35KB），上传后立即切换生效。</div>
          <div style="display:flex;gap:8px;flex-wrap:wrap;">
            <button type="button" class="btn-primary" id="rsdBtnUploadPhoto">上传并设为待机壁纸</button>
            <button type="button" class="btn-secondary" id="rsdBtnClearPhoto">清除照片</button>
          </div>
        </div>
      </div>
    </div>

    <div class="glass-card">
      <div class="card-title"><span>⚙️ 待机外观与行为</span></div>
      <div class="form-group">
        <label class="form-label">世界地图城市</label>
        <select id="rsdSelCity" class="form-select">
          <option value="0">上海 (UTC+8)</option>
          <option value="1">北京 (UTC+8)</option>
          <option value="2">东京 (UTC+9)</option>
          <option value="3">莫斯科 (UTC+3)</option>
          <option value="4">伦敦 (UTC+0)</option>
          <option value="5">纽约 (UTC-5)</option>
          <option value="6">悉尼 (UTC+10)</option>
        </select>
      </div>
      <div class="form-group">
        <label class="form-label">屏幕夜间护眼主题</label>
        <select id="rsdSelTheme" class="form-select">
          <option value="2">自动护眼（22:00 - 07:00 夜间红）</option>
          <option value="0">始终经典黑</option>
          <option value="1">始终夜间红</option>
        </select>
      </div>
      <div style="display:grid;grid-template-columns:1fr 1fr;gap:12px;">
        <div class="form-group">
          <label class="form-label">无操作返回待机</label>
          <select id="rsdSelIdle" class="form-select">
            <option value="15">15 秒</option>
            <option value="30">30 秒</option>
            <option value="45">45 秒</option>
            <option value="60">60 秒</option>
            <option value="120">120 秒</option>
          </select>
        </div>
        <div class="form-group">
          <label class="form-label">触控提示音</label>
          <select id="rsdSelBeep" class="form-select">
            <option value="1">开启</option>
            <option value="0">静音</option>
          </select>
        </div>
      </div>
      <button type="button" class="btn-primary" id="rsdBtnSaveCfg" style="margin-top:6px;">💾 保存配置并立即生效</button>
    </div>
  </div>
</div>
<!-- RSD-STANDBY-TAB-END -->
"""

THEME_AND_PRUNE_JS = """<!-- RSD-THEME-JS-BEGIN -->
<script>
(function(){
  /* 1. StandByRSD 夜间红 / 经典黑切换 */
  function applyTheme(m){
    if(m==='red') document.documentElement.setAttribute('data-rsd-theme','red');
    else document.documentElement.removeAttribute('data-rsd-theme');
    var b=document.getElementById('rsdThemeToggle');
    if(b) b.textContent=(m==='red')?'☀️ 经典黑':'🌙 夜间红';
  }
  window.__toggleRsdTheme=function(){
    var next=(localStorage.getItem('rsd_web_theme')==='red')?'classic':'red';
    localStorage.setItem('rsd_web_theme',next);
    applyTheme(next);
  };
  applyTheme(localStorage.getItem('rsd_web_theme')||'classic');

  /* 2. 内嵌「待机画面与模板」Tab 逻辑 */
  var rsdState={default_view:0,idle_sec:45,theme:2,beep_on:1,world_city:0};
  var rsdBlob=null;

  function rsdExec(cmd){
    return fetch('/cgi-bin/api.cgi?action=exec_cmd',{
      method:'POST',headers:{'Content-Type':'application/json'},
      body:JSON.stringify({cmd:cmd})
    }).then(function(r){return r.text();});
  }
  function rsdToast(msg,err){
    if(typeof showToast==='function') showToast(msg,!!err);
  }
  function rsdRender(){
    document.querySelectorAll('.rsd-tpl-card').forEach(function(el){
      el.classList.toggle('on', Number(el.dataset.tpl)===Number(rsdState.default_view));
    });
    var c=document.getElementById('rsdSelCity'); if(c) c.value=String(rsdState.world_city);
    var t=document.getElementById('rsdSelTheme'); if(t) t.value=String(rsdState.theme);
    var i=document.getElementById('rsdSelIdle'); if(i) i.value=String(rsdState.idle_sec);
    var b=document.getElementById('rsdSelBeep'); if(b) b.value=String(rsdState.beep_on);
  }
  function rsdLoad(){
    rsdExec('cat /data/scripts/dev/standby_config.json 2>/dev/null').then(function(txt){
      var m=txt.match(/"output"\\s*:\\s*"([\\s\\S]*?)"\\s*\\}/);
      var raw=m?m[1].replace(/\\\\n/g,'\\n').replace(/\\\\"/g,'"'):txt;
      var jm=raw.match(/\\{[\\s\\S]*\\}/);
      if(jm){
        var cfg=JSON.parse(jm[0]);
        ['default_view','idle_sec','theme','beep_on','world_city'].forEach(function(k){
          if(typeof cfg[k]==='number') rsdState[k]=cfg[k];
        });
      }
      rsdRender();
    }).catch(function(){rsdRender();});
  }
  function rsdSave(){
    rsdState.world_city=Number(document.getElementById('rsdSelCity').value);
    rsdState.theme=Number(document.getElementById('rsdSelTheme').value);
    rsdState.idle_sec=Number(document.getElementById('rsdSelIdle').value);
    rsdState.beep_on=Number(document.getElementById('rsdSelBeep').value);
    var js=JSON.stringify(rsdState,null,2);
    var cmd="cat << 'EOF' > /data/scripts/dev/standby_config.json\\n"+js+"\\nEOF\\n";
    rsdExec(cmd).then(function(){
      rsdToast('✅ 待机配置已保存，屏幕 1 秒内热切换！',false);
    }).catch(function(e){rsdToast('❌ 保存失败：'+e.message,true);});
  }

  /* 3. 精简已失效的旧引擎空转卡片（隐藏而非删 DOM，确保旧 JS 零报错） */
  function hideCardByTitle(tabId, keywords){
    var tab=document.getElementById(tabId);
    if(!tab) return;
    tab.querySelectorAll('.glass-card, .slot-card').forEach(function(card){
      var h=card.querySelector('.card-title, h3, h4');
      var txt=h?h.textContent:'';
      for(var i=0;i<keywords.length;i++){
        if(txt.indexOf(keywords[i])>=0){ card.style.display='none'; break; }
      }
    });
  }

  function pruneObsoleteUI(){
    /* tab-screen: 隐藏旧版打开锁屏/打开设置按钮与动效实验室 */
    var scr=document.getElementById('tab-screen');
    if(scr){
      scr.querySelectorAll('button').forEach(function(btn){
        var oc=btn.getAttribute('onclick')||'';
        var tx=btn.textContent||'';
        if(oc.indexOf('open_lockscreen')>=0 || oc.indexOf('open_settings')>=0 ||
           tx.indexOf('动效实验室')>=0 || tx.indexOf('锁屏')>=0 && oc.indexOf('Lock')>=0){
          btn.style.display='none';
        }
      });
    }

    /* tab-settings: 隐藏仅写旧 sys_settings.json 且已被 StandByRSD 接管的卡片 */
    hideCardByTitle('tab-settings', [
      '按键音量',
      '自动待机时间',
      '系统默认主页与开机直达',
      '待机锁屏与微光时钟',
      '夜间勿扰模式'
    ]);
    var setTab=document.getElementById('tab-settings');
    if(setTab && !document.getElementById('rsdSettingsTip')){
      var tip=document.createElement('div');
      tip.id='rsdSettingsTip';
      tip.className='glass-card';
      tip.style.marginBottom='16px';
      tip.innerHTML='<div style="display:flex;justify-content:space-between;align-items:center;gap:12px;flex-wrap:wrap;">'
        +'<div><strong>🖼️ 待机模板、夜间护眼、待机时长与触控音效已统一迁移至「待机画面与模板」</strong>'
        +'<div style="font-size:12px;color:var(--text-secondary);margin-top:4px;">屏幕亮度、4 位 PIN 密码锁、HomeKit、Aqara 云端与 OTA 更新仍在此页管理并实时生效。</div></div>'
        +'<button type="button" class="btn-primary" onclick="switchTab(\\'standby\\', document.querySelector(\\'button[onclick*=standby]\\'))">前往待机画面设置 →</button>'
        +'</div>';
      setTab.insertBefore(tip, setTab.firstChild);
    }

    /* tab-ha_config: 隐藏旧锁屏文字与旧 ha_cards 列表 */
    hideCardByTitle('tab-ha_config', [
      '锁屏自定义信息',
      '从 Home Assistant 添加智能设备卡片'
    ]);
    var haTab=document.getElementById('tab-ha_config');
    if(haTab && !document.getElementById('rsdHaTip')){
      var htip=document.createElement('div');
      htip.id='rsdHaTip';
      htip.className='glass-card';
      htip.style.marginTop='16px';
      htip.innerHTML='<strong>✨ StandByRSD 自动实体发现</strong>'
        +'<div style="font-size:13px;color:var(--text-secondary);margin-top:6px;">保存上方 Home Assistant 地址与令牌后，StandByRSD 会自动拉取空调、窗帘、风扇、除湿机、场景与媒体实体并生成专属控制页；如需自定义网格布局，请使用「🎨 首页可视化排版编辑器」。</div>';
      haTab.appendChild(htip);
    }

    /* tab-editor: 隐藏旧引擎专属样式字段（保留网格/位置/实体/继电器/名称） */
    var ed=document.getElementById('tab-editor');
    if(ed){
      var obsoleteLabels=['名称颜色','图标 (可选择)','展示背景颜色','启用背景','外框颜色','启用外框','状态外框','背景图片','操作方式','内联操作','显示模式行','显示离开模式行'];
      ed.querySelectorAll('.form-group').forEach(function(fg){
        var lb=fg.querySelector('label');
        var tx=lb?lb.textContent:'';
        for(var i=0;i<obsoleteLabels.length;i++){
          if(tx.indexOf(obsoleteLabels[i])>=0){ fg.style.display='none'; break; }
        }
      });
    }
  }

  document.addEventListener('DOMContentLoaded', function(){
    pruneObsoleteUI();
    var grid=document.getElementById('rsdTplGrid');
    if(grid){
      grid.addEventListener('click',function(e){
        var c=e.target.closest('.rsd-tpl-card');
        if(!c) return;
        rsdState.default_view=Number(c.dataset.tpl);
        rsdRender();
      });
    }
    var btnSave=document.getElementById('rsdBtnSaveCfg');
    if(btnSave) btnSave.addEventListener('click', rsdSave);

    var inp=document.getElementById('rsdPhotoInput');
    if(inp){
      inp.addEventListener('change',function(e){
        var f=e.target.files[0]; if(!f) return;
        var img=new Image();
        img.onload=function(){
          var cv=document.getElementById('rsdCropCanvas');
          var ctx=cv.getContext('2d');
          var s=Math.min(img.width,img.height);
          ctx.drawImage(img,(img.width-s)/2,(img.height-s)/2,s,s,0,0,480,480);
          cv.style.display='block';
          var ph=document.getElementById('rsdPhotoPh'); if(ph) ph.style.display='none';
          cv.toBlob(function(b){rsdBlob=b;},'image/jpeg',0.88);
        };
        img.src=URL.createObjectURL(f);
      });
    }
    var btnUp=document.getElementById('rsdBtnUploadPhoto');
    if(btnUp){
      btnUp.addEventListener('click',function(){
        if(!rsdBlob){ rsdToast('请先选择一张 JPG/PNG/WebP 图片',true); return; }
        rsdToast('正在上传 480×480 照片...',false);
        rsdBlob.arrayBuffer().then(function(buf){
          return fetch('/cgi-bin/api.cgi?action=upload_file&name=dev%2Fstandby_photo.jpg',{method:'POST',body:buf});
        }).then(function(r){
          if(!r.ok) throw new Error('HTTP '+r.status);
          return rsdExec('mv -f /data/scripts/dev%2Fstandby_photo.jpg /data/scripts/dev/standby_photo.jpg 2>/dev/null; rm -f /data/scripts/dev/standby_photo.png');
        }).then(function(){
          rsdState.default_view=1;
          rsdRender();
          rsdSave();
        }).catch(function(e){rsdToast('❌ 上传失败：'+e.message,true);});
      });
    }
    var btnClr=document.getElementById('rsdBtnClearPhoto');
    if(btnClr){
      btnClr.addEventListener('click',function(){
        rsdExec('rm -f /data/scripts/dev/standby_photo.jpg /data/scripts/dev/standby_photo.png /data/scripts/dev%2Fstandby_photo.*').then(function(){
          rsdBlob=null;
          var cv=document.getElementById('rsdCropCanvas'); if(cv) cv.style.display='none';
          var ph=document.getElementById('rsdPhotoPh'); if(ph) ph.style.display='inline';
          rsdToast('已清除自定义照片',false);
        });
      });
    }
    rsdLoad();
  });
})();
</script>
<!-- RSD-THEME-JS-END -->
"""


def patch_html(path):
    html = open(path, "r", encoding="utf-8").read()
    css = open(CSS_PATH, "r", encoding="utf-8").read()

    # 1. CSS 主题
    css_block = f"/* RSD-WEB-THEME-BEGIN */\n{css}\n/* RSD-WEB-THEME-END */\n"
    if "/* RSD-WEB-THEME-BEGIN */" in html:
        html = re.sub(r"/\* RSD-WEB-THEME-BEGIN \*/[\s\S]*?/\* RSD-WEB-THEME-END \*/\n?", lambda _: css_block, html, count=1)
    else:
        html = html.replace("</style>", css_block + "  </style>", 1)

    # 2. 导航按钮：把旧的外链 <a> 升级为原生 Tab 按钮
    nav_btn = '<button class="tab-btn" onclick="switchTab(\'standby\', this)">🖼️ 待机画面与模板</button>'
    html = re.sub(r'<a[^>]*href="/standby_settings\.html"[^>]*>.*?</a>', lambda _: nav_btn, html)
    if "switchTab('standby'" not in html:
        marker = "首页可视化排版编辑器</button>"
        if marker in html:
            html = html.replace(marker, marker + "\n      " + nav_btn, 1)

    # 3. 顶部夜间红切换按钮
    toggle_marker = '在线运行中</span>'
    toggle_btn = '\n      <button class="rsd-theme-toggle" id="rsdThemeToggle" type="button" onclick="window.__toggleRsdTheme()">🌙 夜间红</button>'
    if 'id="rsdThemeToggle"' not in html and toggle_marker in html:
        html = html.replace(toggle_marker, toggle_marker + toggle_btn, 1)

    # 4. 内嵌 tab-standby（放在 <div id="tab-ha_config" 之前）
    if "<!-- RSD-STANDBY-TAB-BEGIN -->" in html:
        html = re.sub(r"<!-- RSD-STANDBY-TAB-BEGIN -->[\s\S]*?<!-- RSD-STANDBY-TAB-END -->\n?", lambda _: STANDBY_TAB_HTML, html, count=1)
    else:
        anchor = '<div id="tab-ha_config"'
        assert anchor in html, "anchor <div id=\"tab-ha_config\" not found"
        html = html.replace(anchor, STANDBY_TAB_HTML + "\n    " + anchor, 1)

    # 5. 主题 + 精简脚本
    if "<!-- RSD-THEME-JS-BEGIN -->" in html:
        html = re.sub(r"<!-- RSD-THEME-JS-BEGIN -->[\s\S]*?<!-- RSD-THEME-JS-END -->\n?", lambda _: THEME_AND_PRUNE_JS, html, count=1)
    else:
        html = html.replace("</body>", THEME_AND_PRUNE_JS + "</body>", 1)

    open(path, "w", encoding="utf-8").write(html)
    print(f"[+] 已完成 StandByRSD 后台升级与精简: {path} ({len(html)} chars)")


if __name__ == "__main__":
    patch_html(sys.argv[1])
