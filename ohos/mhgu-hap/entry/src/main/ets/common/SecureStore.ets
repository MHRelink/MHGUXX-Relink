import { util } from '@kit.ArkTS';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { BusinessError } from '@kit.BasicServicesKit';

// 坚果云应用密码的本地存储：base64 混淆（非加密），与 ini 同级（配置目录内）。
// 本机 HUKS 的 AES-GCM session 与 cryptoFramework 的 DECRYPT_MODE init 都不稳定，故不做加密存储。

const B64: util.Base64Helper = new util.Base64Helper();
const ENCODER: util.TextEncoder = new util.TextEncoder();
const DECODER: util.TextDecoder = new util.TextDecoder('utf-8');

export async function encryptSecret(plain: string): Promise<string> {
  if (plain.length === 0) return '';
  const out: string = B64.encodeToStringSync(ENCODER.encode(plain));
  return out;
}

// 解密结果带原因：空串且 ok=false 说明存的内容坏了（要让玩家知道，别静默当空密码）
export interface DecryptResult {
  ok: boolean;
  value: string;
  reason: string;
}

export async function decryptSecretEx(stored: string): Promise<DecryptResult> {
  if (stored.length === 0) return { ok: true, value: '', reason: '' };
  try {
    const raw: Uint8Array = B64.decodeSync(stored);
    const v: string = DECODER.decodeToString(raw);
    return { ok: true, value: v, reason: '' };
  } catch (e) {
    SECERR('decrypt', e);
    return { ok: false, value: '', reason: '存的密码格式不对，请重新输入应用密码' };
  }
}

export async function decryptSecret(stored: string): Promise<string> {
  const r: DecryptResult = await decryptSecretEx(stored);
  return r.ok ? r.value : '';
}

function SECERR(step: string, e: Object): void {
  const be = e as BusinessError;
  hilog.error(0x0000, 'SEC', '%{public}s FAIL code=%{public}d msg=%{public}s', step, be.code, be.message ?? '');
}
