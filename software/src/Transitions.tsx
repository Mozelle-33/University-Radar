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
  return (
    <motion.div
      className="page-content"
      inert={!visible || undefined}
      aria-hidden={!visible || undefined}
      style={visible ? { position: "relative", top: 0 } : {
        position: "absolute", top: -scroll, left: 0, right: 0, maxHeight: window.innerHeight + scroll,
      }}
      initial={reduced ? false : { opacity: 0, x: distance }}
      animate={{ opacity: 1, x: 0 }}
      transition={reduced ? { duration: 0 } : {
        x: { duration: 0.38, ease: settle },
        opacity: { duration: 0.22, delay: 0.05, ease: "easeOut" },
      }}
      exit={{
        opacity: 0,
        x: -distance * 0.6,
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
      exit={{ opacity: 0, scale: reduced ? 1 : 0.97 }}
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
      initial={{ opacity: 0, x: reduced ? 0 : screen === "encounter" ? -16 : 16 }}
      animate={{ opacity: 1, x: 0 }}
      exit={{ opacity: 0, transition: { duration: reduced ? 0 : 0.1 } }}
      transition={{ duration: reduced ? 0 : 0.24, ease: settle }}
    >
      {children}
    </motion.div>
  );
}

export function DialogLayer({ screen, native, onClose, origin, children }: DialogLayerProps) {
  const root = useRef<HTMLDivElement>(null);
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
    if (!sheet) return;
    const previous = lastHeight.current;
    const height = sheet.offsetHeight;
    const position = scrollPositions.current.get(screen) ?? 0;
    sheet.scrollTop = position;
    sheet.querySelector<HTMLElement>(".dialog-content:not([inert]) header button")?.focus({ preventScroll: true });
    // Animate the container instead of stretching the text with a scale transform.
    const resizing = !reduced && previous && height !== previous
      ? sheet.animate([{ height: `${previous}px` }, { height: `${height}px` }], {
          duration: 270,
          easing: "cubic-bezier(.2,.82,.23,1)",
        })
      : null;
    lastHeight.current = height;
    const observer = new ResizeObserver(() => {
      lastHeight.current = sheet.offsetHeight;
    });
    observer.observe(sheet);
    return () => {
      observer.disconnect();
      resizing?.cancel();
    };
  }, [screen, reduced]);

  const closed = native
    ? { x: 0, y: "102%", scale: 1, opacity: 1 }
    : { ...initialPosition, scale: 0.91, opacity: 0 };
  const open = { x: 0, y: native ? "0%" : 0, scale: 1, opacity: 1 };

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
        className="modal"
        inert={!visible || undefined}
        ref={root}
        onScroll={(event) => scrollPositions.current.set(screen, event.currentTarget.scrollTop)}
        initial={reduced ? false : closed}
        animate={open}
        transition={{ duration: reduced ? 0 : native ? 0.44 : 0.32, ease: settle }}
        exit={{
          ...(reduced ? open : closed),
          transition: { duration: reduced ? 0 : native ? 0.29 : 0.23, ease: release },
        }}
      >
        <AnimatePresence initial={false}>
          <DialogContent key={screen} screen={screen}>{children}</DialogContent>
        </AnimatePresence>
      </motion.div>
    </div>
  );
}
