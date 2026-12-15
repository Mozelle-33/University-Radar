import { Capacitor, registerPlugin, type PluginListenerHandle } from "@capacitor/core";
import { useEffect, useRef, useState } from "react";

type Mode = "welcome" | "tabs" | "hidden";
type RenderState = { mode: Mode; labels: string[]; selected: number };
type Action = { mode: Mode; index: number };

interface RadarGlassPlugin {
  render(options: RenderState): Promise<void>;
  addListener(name: "select", callback: (action: Action) => void): Promise<PluginListenerHandle>;
}

const glass = registerPlugin<RadarGlassPlugin>("RadarGlass");
const supported = Capacitor.getPlatform() === "ios" && Capacitor.isPluginAvailable("RadarGlass");

export function useAppleGlass(options: RenderState & {
  language: string;
  onSelect: (index: number) => void;
}) {
  const current = useRef(options);
  current.current = options;
  const [listening, setListening] = useState(false);
  const [mounted, setMounted] = useState(false);
  const { mode, selected, language } = options;

  useEffect(() => {
    if (!supported) return;
    let disposed = false;
    const handle = glass.addListener("select", (action) => {
      const { mode, labels, onSelect } = current.current;
      if (!disposed && mode !== "hidden" && mode === action.mode &&
          Number.isInteger(action.index) && action.index >= 0 && action.index < labels.length) {
        onSelect(action.index);
      }
    });
    void handle.then(() => {
      if (!disposed) setListening(true);
    }).catch(() => setMounted(false));
    return () => {
      disposed = true;
      void handle.then((listener) => listener.remove()).catch(() => {});
    };
  }, []);

  useEffect(() => {
    if (!listening) return;
    let stale = false;
    void glass.render({ mode, selected, labels: current.current.labels }).then(() => {
      if (!stale) setMounted(true);
    }).catch(() => {
      if (!stale) setMounted(false);
    });
    return () => { stale = true; };
  }, [listening, mode, language, selected]);

  return mounted;
}
