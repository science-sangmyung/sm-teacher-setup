const fs = require('fs');
const path = require('path');
const assert = require('assert');
const { chromium } = require(process.env.PLAYWRIGHT_MODULE || 'playwright');

(async () => {
  const root = path.resolve(__dirname, '..');
  const browser = await chromium.launch(process.env.CHROMIUM_PATH ? { executablePath: process.env.CHROMIUM_PATH } : {});
  try {
    const page = await browser.newPage({ viewport: { width: 1100, height: 700 } });
    const errors = [];
    page.on('pageerror', e => errors.push(e.message));
    await page.route(/^https?:/, route => route.abort());
    const fixture = process.argv[2] ? JSON.parse(fs.readFileSync(process.argv[2], 'utf8')) : {
      ok: true, report: '진단 보고서',
      data: {
        nicStatus:'ok', nicVal:'Wi-Fi', nicSub:'Wi-Fi (1 Gbps)',
        ipStatus:'warn', ipVal:'192.168.0.2', ipSub:'GW 192.168.0.1',
        gwStatus:'err', gwVal:'응답 없음', gwSub:'학교 게이트웨이 확인',
        netStatus:'ok', netVal:'연결 정상', netSub:'HTTPS 정상',
        dupStatus:'ok', dupVal:'충돌 없음', dupSub:'중복 IP 없음',
        spoolStatus:'warn', spoolVal:'실행 중', spoolSub:'대기 중인 인쇄 작업 1건'
      }
    };
    await page.addInitScript(fixture => {
      const listeners = [];
      window.testMode = 'success';
      window.chrome = { webview: {
        addEventListener(type, fn) { if (type === 'message') listeners.push(fn); },
        postMessage(raw) {
          const req = JSON.parse(raw);
          let res = { ok: false, error: '테스트 환경' };
          if (req.action === 'loadConfig') res = { ok: true, customApiUrl: '' };
          if (req.action === 'checkReadiness') res = { ok: true, message: '• Windows 방화벽: 활성 (Domain, Private, Public)\n#< CLIXML\n<Objs><Obj S="progress" /></Objs>' };
          if (req.action === 'runDiagnostics') {
            if (window.testMode === 'success') res = fixture;
            else if (window.testMode === 'missing') res = { ok: true };
            else res = { ok: false, error: '진단 오류 ' + '긴오류'.repeat(1000) };
          }
          setTimeout(() => listeners.forEach(fn => fn({ data: JSON.stringify({ id: req.id, ...res }) })), 0);
        }
      }};
    }, fixture);
    await page.goto('file://' + path.join(root, 'ui/index.html'));
    await page.locator('[data-tab="diag"]').click();

    for (const [width, height] of [[1100,700],[1280,800],[900,560]]) {
      await page.setViewportSize({ width, height });
      const footer = await page.evaluate(() => {
        const f = document.querySelector('.app-footer').getBoundingClientRect();
        const b = document.querySelector('.pw-badge-pill').getBoundingClientRect();
        const c = document.querySelector('.credit-line').getBoundingClientRect();
        const m = document.querySelector('.main').getBoundingClientRect();
        return { top:f.top, bottom:f.bottom, badgeBottom:b.bottom, creditBottom:c.bottom,
          center:b.left+b.width/2, mainCenter:m.left+m.width/2, height:innerHeight };
      });
      assert(footer.top >= 0 && footer.bottom <= footer.height + 1, JSON.stringify(footer));
      assert(footer.badgeBottom <= footer.bottom && footer.creditBottom <= footer.bottom, JSON.stringify(footer));
      assert(Math.abs(footer.center - footer.mainCenter) < 2, JSON.stringify(footer));
    }

    await page.setViewportSize({ width:1100, height:700 });
    await page.locator('#btnRunDiag').click();
    await page.waitForFunction(() => !document.getElementById('btnRunDiag').disabled);
    for (const [prefix,key] of [['Nic','nic'],['Ip','ip'],['Gw','gw'],['Net','net'],['Dup','dup'],['Spool','spool']]) {
      const status = fixture.data[key+'Status'];
      assert.equal(await page.locator('#dBadge'+prefix).textContent(), {ok:'정상',warn:'주의',err:'점검 필요'}[status]);
      assert.equal(await page.locator('#dBadge'+prefix).getAttribute('class'), 'badge badge-'+status);
      assert.equal(await page.locator('#dVal'+prefix).textContent(), String(fixture.data[key+'Val']));
      assert.equal(await page.locator('#dSub'+prefix).textContent(), String(fixture.data[key+'Sub']));
    }
    assert.equal(await page.locator('#btnCopyDiag').isDisabled(), false);

    await page.evaluate(() => { window.testMode = 'error'; });
    await page.locator('#btnRunDiag').click();
    await page.waitForFunction(() => !document.getElementById('btnRunDiag').disabled);
    const toast = await page.locator('#toast').evaluate(el => {
      const r=el.getBoundingClientRect(), s=getComputedStyle(el);
      return {left:r.left,right:r.right,top:r.top,bottom:r.bottom,width:r.width,height:r.height,
        length:Array.from(el.textContent).length,overflow:s.overflowY,whiteSpace:s.whiteSpace};
    });
    assert(toast.left >= 0 && toast.right <= 1100 && toast.top >= 0 && toast.bottom <= 700, JSON.stringify(toast));
    assert(toast.width <= 560 && toast.height <= 180, JSON.stringify(toast));
    assert(toast.length <= 401, JSON.stringify(toast));
    assert.equal(toast.overflow,'auto');
    assert.equal(toast.whiteSpace,'pre-wrap');

    await page.evaluate(() => { window.testMode = 'missing'; });
    await page.locator('#btnRunDiag').click();
    await page.waitForFunction(() => !document.getElementById('btnRunDiag').disabled);
    assert.match(await page.locator('#toast').textContent(), /자가진단 결과를 읽지 못했습니다/);

    await page.locator('[data-tab="newbie"]').click();
    await page.locator('#btnCheckReadiness').click();
    await page.waitForFunction(() => !document.getElementById('btnCheckReadiness').disabled);
    assert.equal(await page.locator('#readinessResultLog').textContent(), '• Windows 방화벽: 활성 (Domain, Private, Public)');
    assert.deepEqual(errors, []);
    if (process.env.SCREENSHOT_PATH) {
      await page.locator('[data-tab="diag"]').click();
      await page.waitForTimeout(800);
      await page.screenshot({path:process.env.SCREENSHOT_PATH});
    }
    console.log('PASS: six diagnostic cards, error handling, bounded toast, status output, and footer at 3 viewport sizes');
  } finally {
    await browser.close();
  }
})().catch(e => { console.error(e); process.exit(1); });
