import { Preferences } from "@capacitor/preferences";
import { BleClient, type ScanResult } from "@capacitor-community/bluetooth-le";
import { SERVICE } from "./protocol";

// Separate from the editable profile, study data and exported encounters.
// Neither a Bluetooth name nor a radio signal strength proves card identity.
const key = "university-radar:personal-card:v1";
export type CardLink = { deviceId: string; serialNumber: string };
export type SetupCard = { deviceId: string; suffix: string };
export type LinkStore = {
  read(): Promise<CardLink | null>;
  save(link: CardLink): Promise<void>;
  clear(): Promise<void>;
};

export const personalCard: LinkStore = {
  async read() {
    try {
      const { value } = await Preferences.get({ key });
      if (value === null) return null;
      const link: unknown = JSON.parse(value);
      if (link && typeof link === "object" &&
          "deviceId" in link && typeof link.deviceId === "string" &&
          link.deviceId.trim() && link.deviceId.length <= 128 &&
          "serialNumber" in link && typeof link.serialNumber === "string" &&
          /^UR-[A-F0-9]{16}$/.test(link.serialNumber)) {
        return { deviceId: link.deviceId, serialNumber: link.serialNumber };
      }
    } catch {
      // A missing or unreadable store must not silently unlock the picker.
    }
    throw new Error("无法读取本机配对记录。请重试，或手动重新识别卡片。");
  },
  async save(link) {
    try {
      await Preferences.set({ key, value: JSON.stringify(link) });
      const saved = await this.read();
      if (saved?.deviceId === link.deviceId && saved.serialNumber === link.serialNumber) return;
    } catch {
      // Fail closed if this phone cannot persist the verified card.
    }
    throw new Error("此手机未能保存配对记录，已停止连接。");
  },
  async clear() {
    try {
      await Preferences.remove({ key });
      if ((await Preferences.get({ key })).value === null) return;
    } catch {
      // Keep the previous selection in the interface on failure.
    }
    throw new Error("无法移除本机配对记录，请重试。");
  },
};

// A fresh advertising name is available while discovery is paused, including
// after a card restart. On iOS device.name may be a cached generic GAP name.
export async function scanSetupCards(signal: AbortSignal): Promise<SetupCard[]> {
  const seen = new Map<string, string>();
  if (signal.aborted) return [];
  try {
    await BleClient.requestLEScan({ services: [SERVICE], allowDuplicates: true },
      ({ device, localName }: ScanResult) => {
        const match = /^UR([A-F0-9]{6})$/.exec(localName ?? "");
        if (match && device.deviceId) seen.set(device.deviceId, match[1]);
      });
    if (!signal.aborted) await new Promise<void>((done) => {
      function finish() {
        clearTimeout(timer);
        signal.removeEventListener("abort", finish);
        done();
      }
      const timer = setTimeout(finish, 3800);
      signal.addEventListener("abort", finish, { once: true });
    });
  } finally {
    await BleClient.stopLEScan();
  }
  if (signal.aborted) return [];
  const cards = Array.from(seen, ([deviceId, suffix]) => ({ deviceId, suffix }));
  if (new Set(seen.values()).size !== cards.length) {
    throw new Error("附近有短编号相同的卡。请只保留目标卡在附近再试。");
  }
  if (!cards.length) {
    throw new Error("未找到带编号的卡。请短按目标卡的 RST，然后立即重新查找。");
  }
  return cards.sort((a, b) => a.suffix.localeCompare(b.suffix));
}
