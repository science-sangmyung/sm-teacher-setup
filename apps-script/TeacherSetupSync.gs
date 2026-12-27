/**
 * 상명고 교사 PC 통합 설정 — 실시간 시트 연동 Apps Script (선택)
 *
 * 기본 모드에서는 프로그램이 '교사용 IP 보기' / '프린터 IP보기' 시트를 직접 실시간 조회합니다.
 * 2월 말 교사 연락처 명부를 비공개 시트에 두고 뒷자리 4자리만 안전하게 연동하고 싶을 때
 * 이 스크립트를 웹 앱(액세스: 모든 사용자)으로 배포한 뒤, 프로그램 왼쪽 아래 [연동 설정]에 주소를 입력하세요.
 */

var TEACHER_SHEET_ID = '1DrVUCuG4z7n_Oi8Cjc1HzGyWnj1NT3EgglTrSzSYdVo';
var PRINTER_SHEET_ID = '18D35_IAU-0enP1CWjM84lUH6nKfVFxgDk3609TfciGk';

function extractLast4_(raw) {
  var digits = String(raw || '').replace(/\D/g, '');
  return digits.length >= 4 ? digits.slice(-4) : '';
}

function normalizeIp_(raw) {
  var s = String(raw || '').trim();
  if (/^10\.45\.9\.\d{1,3}$/.test(s)) return s;
  if (/^\d{1,3}$/.test(s)) {
    var n = Number(s);
    if (n >= 1 && n <= 254) return '10.45.9.' + n;
  }
  return '';
}

function doGet() {
  var tSheet = SpreadsheetApp.openById(TEACHER_SHEET_ID).getSheets()[0];
  var tVals = tSheet.getDataRange().getDisplayValues();
  var tHead = tVals[0] || [];
  var idxDept = tHead.findIndex(function(h) { return /부서|소속|dept/i.test(h); });
  var idxName = tHead.findIndex(function(h) { return /이름|성명|교사|name/i.test(h); });
  var idxIp = tHead.findIndex(function(h) { return /ip|아이피/i.test(h); });
  var idxPhone = tHead.findIndex(function(h) { return /전화|연락|휴대|핸드폰|뒷자리|phone|tel/i.test(h); });

  var teachers = [];
  for (var i = 1; i < tVals.length; i++) {
    var r = tVals[i];
    var name = String(r[idxName >= 0 ? idxName : 1] || '').trim();
    var dept = String(r[idxDept >= 0 ? idxDept : 0] || '').trim();
    var ip = normalizeIp_(r[idxIp >= 0 ? idxIp : 2]);
    var phoneLast4 = idxPhone >= 0 ? extractLast4_(r[idxPhone]) : '';
    if (name && ip) {
      teachers.push({ name: name, dept: dept || '미지정', ip: ip, phoneLast4: phoneLast4 });
    }
  }

  var pSheet = SpreadsheetApp.openById(PRINTER_SHEET_ID).getSheets()[0];
  var pVals = pSheet.getDataRange().getDisplayValues();
  var pHead = pVals[0] || [];
  var pIdxDept = pHead.findIndex(function(h) { return /부서|위치|장소|이름|dept/i.test(h); });
  var pIdxIp = pHead.findIndex(function(h) { return /ip|아이피/i.test(h); });

  var rawPrinters = [];
  var counts = {};
  for (var j = 1; j < pVals.length; j++) {
    var pr = pVals[j];
    var pDept = String(pr[pIdxDept >= 0 ? pIdxDept : 0] || '').trim();
    var pIp = normalizeIp_(pr[pIdxIp >= 0 ? pIdxIp : 1]);
    if (pDept && pIp) {
      counts[pDept] = (counts[pDept] || 0) + 1;
      rawPrinters.push({ dept: pDept, ip: pIp });
    }
  }
  var seen = {};
  var printers = rawPrinters.map(function(item) {
    seen[item.dept] = (seen[item.dept] || 0) + 1;
    return {
      dept: item.dept,
      label: counts[item.dept] > 1 ? item.dept + ' ' + seen[item.dept] : item.dept,
      ip: item.ip
    };
  });

  var out = {
    updatedAt: new Date().toISOString(),
    hasPhoneColumn: idxPhone >= 0,
    teachers: teachers,
    printers: printers
  };
  return ContentService.createTextOutput(JSON.stringify(out))
    .setMimeType(ContentService.MimeType.JSON);
}
