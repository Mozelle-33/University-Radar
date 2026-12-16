import { beforeEach, describe, expect, it, vi } from "vitest";

const mock = vi.hoisted(() => ({
  get: vi.fn(),
  set: vi.fn(),
  remove: vi.fn(),
}));
vi.mock("@capacitor/preferences", () => ({ Preferences: mock }));
vi.mock("@capacitor-community/bluetooth-le", () => ({ BleClient: {} }));
import { personalCard } from "./pairedCard";

const key = "university-radar:personal-card:v1";
const link = { deviceId: "peripheral", serialNumber: "UR-0123456789ABCDEF" };

beforeEach(() => {
  vi.resetAllMocks();
  const storage = new Map<string, string>();
  mock.get.mockImplementation(async ({ key }) => ({ value: storage.get(key) ?? null }));
  mock.set.mockImplementation(async ({ key, value }) => { storage.set(key, value); });
  mock.remove.mockImplementation(async ({ key }) => { storage.delete(key); });
});

describe("phone card preference", () => {
  it("stores just the verified identity and removes only the dedicated preference", async () => {
    expect(await personalCard.read()).toBeNull();
    await personalCard.save(link);
    expect(mock.set).toHaveBeenCalledWith({ key, value: JSON.stringify(link) });
    expect(await personalCard.read()).toEqual(link);
    await personalCard.clear();
    expect(mock.remove).toHaveBeenCalledWith({ key });
    expect(await personalCard.read()).toBeNull();
  });
  it.each(["", "null", "not json", "{}", JSON.stringify({ ...link, deviceId: " " }),
    JSON.stringify({ ...link, serialNumber: "UR-Radar" })])("fails closed on a malformed selection %s", async (value) => {
    mock.get.mockResolvedValue({ value });
    await expect(personalCard.read()).rejects.toThrow("无法读取");
    expect(mock.remove).not.toHaveBeenCalled();
  });
  it("reports failure if a native store silently drops a write", async () => {
    mock.set.mockResolvedValue(undefined);
    await expect(personalCard.save(link)).rejects.toThrow("未能保存");
  });
});
