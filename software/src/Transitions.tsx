import { useLayoutEffect, useRef, useState, type ReactNode } from "react";
import { AnimatePresence, motion, useIsPresent, usePresenceData, useReducedMotion } from "motion/react";

const settle = [0.2, 0.82, 0.23, 1] as const;
const release = [0.32, 0.04, 0.58, 1] as const;

type PageChange = { tab: string; direction: number; scroll: number };

export function PageStack({ navigation, notices, children }: {
  navigation: PageChange;
  notices: ReactNode;
  children: ReactNode;
}) {
  return (
    <main id="main">
      {notices}
      <div className="page-stack">
        <AnimatePresence initial={false} custom={navigation}>
          <Page key={navigation.tab}>{children}</Page>
        </AnimatePresence>
      </div>
    </main>
  );
}

function Page({ children }: { children: ReactNode }) {
  const visible = useIsPresent();
  const reduced = useReducedMotion();
  const { direction, scroll } = usePresenceData() as PageChange;
  const distance = reduced ? 0 : direction * 32;
  // Keep each move a single transform that WebKit can composite independently
  // of the JavaScript animation clock in the embedded browser.
  return (
    <motion.div
      className="page-content"
      inert={!visible || undefined}
      aria-hidden={!visible || undefined}
      style={visible ? { position: "relative", top: 0 } : {
        position: "absolute", top: -scroll, left: 0, right: 0, maxHeight: window.innerHeight + scroll,
      }}
      initial={reduced ? false : { opacity: 0, transform: `translate3d(${distance}px, 0, 0)` }}
      animate={{ opacity: 1, transform: "translate3d(0px, 0, 0)" }}
      transition={reduced ? { duration: 0 } : {
        transform: { duration: 0.38, ease: settle },
        opacity: { duration: 0.22, delay: 0.05, ease: "easeOut" },
      }}
      exit={{
        opacity: 0,
        transform: `translate3d(${-distance * 0.6}px, 0, 0)`,
        transition: { duration: reduced ? 0 : 0.16, ease: "easeInOut" },
      }}
    >
      {children}
    </motion.div>
  );
}

export function WelcomeLayer({ children }: { children: ReactNode }) {
  const visible = useIsPresent();
  const reduced = useReducedMotion();
  return (
    <motion.div
      className="welcome-backdrop"
      inert={!visible || undefined}
      exit={{ opacity: 0, transform: reduced ? "none" : "scale(0.97)" }}
      transition={{ duration: reduced ? 0 : 0.22, ease: "easeInOut" }}
    >
      {children}
    </motion.div>
  );
}

type DialogLayerProps = {
  screen: string;
  children: ReactNode;
  native: boolean;
  onClose: () => void;
  origin: HTMLElement | null;
};

function DialogContent({ screen, children }: { screen: string; children: ReactNode }) {
  const visible = useIsPresent();
  const reduced = useReducedMotion();
  return (
    <motion.div
      className="dialog-content"
      inert={!visible || undefined}
      aria-hidden={!visible || undefined}
      initial={reduced ? false : {
        opacity: 0, transform: `translate3d(${screen === "encounter" ? -16 : 16}px, 0, 0)`,
      }}
      animate={{ opacity: 1, transform: "translate3d(0px, 0, 0)" }}
      exit={{ opacity: 0, transition: { duration: reduced ? 0 : 0.1 } }}
      transition={{ duration: reduced ? 0 : 0.24, ease: settle }}
    >
      {children}
    </motion.div>
  );
}

export function DialogLayer({ screen, native, onClose, origin, children }: DialogLayerProps) {
  const root = useRef<HTMLDivElement>(null);
  const surface = useRef<HTMLDivElement>(null);
  const visible = useIsPresent();
  const reduced = useReducedMotion();
  const scrollPositions = useRef(new Map<string, number>());
  const opener = useRef(origin ?? document.activeElement);
  const lastHeight = useRef(0);
  const [initialPosition] = useState(() => {
    const rect = origin?.getBoundingClientRect();
    return rect ? {
      x: (rect.left + rect.width / 2 - window.innerWidth / 2) * 0.085,
      y: (rect.top + rect.height / 2 - window.innerHeight / 2) * 0.13,
    } : { x: 0, y: 22 };
  });

  useLayoutEffect(() => {
    const previousOverflow = document.body.style.overflow;
    const previousFocus = opener.current;
    document.body.style.overflow = "hidden";
    return () => {
      document.body.style.overflow = previousOverflow;
      if (previousFocus instanceof HTMLElement && previousFocus.isConnected) {
        previousFocus.focus({ preventScroll: true });
      }
    };
  }, []);

  useLayoutEffect(() => {
    if (!visible) return;
    const handleKey = (event: KeyboardEvent) => {
      if (event.key === "Escape") {
        event.preventDefault();
        onClose();
      }
      if (event.key !== "Tab") return;
      const items = root.current?.querySelector(".dialog-content:not([inert])")?.querySelectorAll<HTMLElement>(
        'button:enabled, input:enabled, select:enabled, textarea:enabled, [tabindex="0"]',
      );
      if (!items?.length) return;
      const first = items[0];
      const last = items[items.length - 1];
      if (!root.current?.contains(document.activeElement) ||
          document.activeElement === (event.shiftKey ? first : last)) {
        event.preventDefault();
        (event.shiftKey ? last : first).focus({ preventScroll: true });
      }
    };
    document.addEventListener("keydown", handleKey);
    return () => document.removeEventListener("keydown", handleKey);
  }, [visible, onClose]);

  // Keep the sheet mounted for transitions between an encounter and its sharing form.
  useLayoutEffect(() => {
    const sheet = root.current;
    const glass = surface.current;
    if (!sheet || !glass) return;
    const previous = lastHeight.current;
    const height = sheet.offsetHeight;
    const position = scrollPositions.current.get(screen) ?? 0;
    sheet.scrollTop = position;
    sheet.querySelector<HTMLElement>(".dialog-content:not([inert]) header button")?.focus({ preventScroll: true });
    // Lay out once. Keep the title aligned with the moving top edge without
    // scaling the text or animating the height of a scroll container.
    const animations: Animation[] = [];
    if (!reduced && previous && height && Math.abs(height - previous) >= 1) {
      const timing = { duration: 270, easing: "cubic-bezier(.2,.82,.23,1)" };
      const offset = (height - previous) * (native ? 1 : 0.5);
      animations.push(
        glass.animate({ transform: [`scaleY(${previous / height})`, "scaleY(1)"] }, timing),
        sheet.animate({ transform: [`translateY(${offset}px)`, "translateY(0px)"] }, timing),
      );
    }
    lastHeight.current = height;
    const observer = new ResizeObserver(([entry]) => {
      lastHeight.current = entry.borderBoxSize?.[0]?.blockSize ?? sheet.offsetHeight;
    });
    observer.observe(sheet);
    return () => {
      observer.disconnect();
      for (const animation of animations) animation.cancel();
    };
  }, [screen, reduced, native]);

  const closed = native
    ? { transform: "translate3d(0, 102%, 0)", opacity: 1 }
    : { transform: `translate3d(${initialPosition.x}px, ${initialPosition.y}px, 0) scale(.91)`, opacity: 0 };
  const open = {
    transform: native ? "translate3d(0, 0%, 0)" : "translate3d(0px, 0px, 0) scale(1)",
    opacity: 1,
  };

  return (
    <div
      className="modal-backdrop"
      onClick={(event) => {
        if (visible && event.target === event.currentTarget) onClose();
      }}
    >
      <motion.div
        className="modal-shade"
        initial={{ opacity: 0 }}
        animate={{ opacity: 1, transition: { duration: reduced ? 0 : 0.22 } }}
        exit={{ opacity: 0, transition: { duration: reduced ? 0 : 0.25, ease: "easeInOut" } }}
      />
      <motion.div
        className="sheet-frame"
        inert={!visible || undefined}
        initial={reduced ? false : closed}
        animate={open}
        transition={{ duration: reduced ? 0 : native ? 0.44 : 0.32, ease: settle }}
        exit={{
          ...(reduced ? open : closed),
          transition: { duration: reduced ? 0 : native ? 0.29 : 0.23, ease: release },
        }}
      >
        <div className="sheet-glass" ref={surface} aria-hidden="true" />
        <div className="modal" ref={root}
          onScroll={(event) => scrollPositions.current.set(screen, event.currentTarget.scrollTop)}>
          <AnimatePresence initial={false}>
            <DialogContent key={screen} screen={screen}>{children}</DialogContent>
          </AnimatePresence>
        </div>
      </motion.div>
    </div>
  );
}
