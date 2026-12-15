import { useState, type PointerEvent } from "react";
import { Rotate3D } from "lucide-react";
import { t } from "./i18n";

// The v0.3 PCB artwork uses these same harmonics to shape its contour lines.
const contour = Array.from({ length: 96 }, (_, index) => {
  const a = (index * Math.PI) / 48;
  const r = 100 * (1 + 0.105 * Math.sin(3 * a + 0.25)
    + 0.085 * Math.cos(2 * a - 0.68) + 0.028 * Math.sin(5 * a + 0.65));
  return `${(r * Math.cos(a)).toFixed(1)},${(r * Math.sin(a) * 1.09).toFixed(1)}`;
}).join(" ");

export function Contours() {
  return (
    <svg className="contours" viewBox="-160 -160 320 320" aria-hidden="true" fill="none">
      {Array.from({ length: 14 }, (_, i) => (
        <polygon key={i} points={contour} transform={`rotate(31) scale(${0.2 + i * 0.119})`}
          vectorEffect="non-scaling-stroke" />
      ))}
    </svg>
  );
}

export function Brand() {
  return (
    <span className="wordmark" aria-label="University Radar">
      <img src="/icon.svg" alt="" width="50" height="50" />
      <span>University <strong>Radar</strong></span>
    </span>
  );
}

function tilt(event: PointerEvent<HTMLButtonElement>) {
  if (event.pointerType !== "mouse" || window.matchMedia("(prefers-reduced-motion: reduce)").matches) return;
  const target = event.currentTarget;
  const bounds = target.getBoundingClientRect();
  const x = (event.clientX - bounds.left) / bounds.width - 0.5;
  const y = (event.clientY - bounds.top) / bounds.height - 0.5;
  target.style.setProperty("--tilt-x", `${-y * 16}deg`);
  target.style.setProperty("--tilt-y", `${x * 21}deg`);
  target.style.setProperty("--shine", `${50 + x * 90}%`);
}

export function CardArtwork() {
  const [front, setFront] = useState(false);
  return (
    <button type="button" className="card-stage"
      aria-label={front ? t("查看雷达卡背面") : t("查看雷达卡正面")}
      onClick={() => setFront(!front)}
      onPointerMove={tilt}
      onPointerLeave={({ currentTarget }) => {
        currentTarget.style.removeProperty("--tilt-x");
        currentTarget.style.removeProperty("--tilt-y");
        currentTarget.style.removeProperty("--shine");
      }}>
      <span className="card-aura" aria-hidden="true" />
      <span className="card-tilt" aria-hidden="true">
        <span className={`card-pair${front ? " show-front" : ""}`}>
          <span className="printed-card printed-front" />
          <span className="printed-card printed-back" />
        </span>
      </span>
      <span className="turn-card"><Rotate3D size={21} strokeWidth={1.6} /></span>
    </button>
  );
}

export function RadarLens() {
  return (
    <div className="frequency-art" aria-hidden="true">
      <span className="orbit orbit-1" />
      <span className="orbit orbit-2" />
      <span className="orbit orbit-3" />
      <span className="sweep" />
      <span className="orbit-point p1" />
      <span className="orbit-point p2" />
      <span className="orbit-point p3" />
      <span className="orbit-core"><img src="/icon.svg" alt="" /></span>
    </div>
  );
}
