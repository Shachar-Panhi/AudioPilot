import { useCallback, useEffect, useRef, useState, type RefObject } from 'react';
import type { AppendLog, PttPacket } from '../../../types';
import { MUTED_STOP_DELAY_MS, PTT_RELEASE_TAIL_MS } from '../constants';

export const usePushToTalk = (
  isInCallRef: RefObject<boolean>,
  isMutedRef: RefObject<boolean>,
  sendPacket: (packet: PttPacket) => boolean,
  onRecording: (isRecording: boolean) => void,
  onRelease: () => void,
  appendLog: AppendLog
) => {
  const [isPttActive, setIsPttActive] = useState<boolean>(false);
  const pttActiveRef = useRef<boolean>(false);
  const stopTimerRef = useRef<number | null>(null);

  const clearStopTimer = useCallback(() => {
    if (stopTimerRef.current !== null) {
      window.clearTimeout(stopTimerRef.current);
      stopTimerRef.current = null;
    }
  }, []);

  const resetPtt = useCallback(() => {
    clearStopTimer();
    pttActiveRef.current = false;
    setIsPttActive(false);
    onRecording(false);
  }, [clearStopTimer, onRecording]);

  const sendPtt = useCallback((active: boolean) => {
    if (!sendPacket({ type: 'ptt', active })) {
      appendLog("Voice command not sent: the call isn't fully connected. Try again in a moment.", 'error');
      if (active) resetPtt();
      return;
    }
    // after the start, so the server already keeps a muted mic's audio from the partner
    if (active) onRecording(true);
    appendLog(
      active ? 'PTT activated - audio is being buffered.' : 'PTT released - buffered audio sent.',
      'system'
    );
  }, [sendPacket, onRecording, appendLog, resetPtt]);

  const setPtt = useCallback((active: boolean) => {
    if (!isInCallRef.current || pttActiveRef.current === active) return;

    pttActiveRef.current = active;
    setIsPttActive(active);

    if (active) {
      // pressed again while the previous release is still in its tail: the server is still recording, so just carry on
      if (stopTimerRef.current !== null) {
        clearStopTimer();
        onRecording(true);
        return;
      }
      sendPtt(true);
      return;
    }

    onRelease();
    stopTimerRef.current = window.setTimeout(() => {
      onRecording(false);
      stopTimerRef.current = window.setTimeout(() => {
        stopTimerRef.current = null;
        sendPtt(false);
      }, isMutedRef.current ? MUTED_STOP_DELAY_MS : 0);
    }, PTT_RELEASE_TAIL_MS);
  }, [isInCallRef, isMutedRef, sendPtt, onRecording, onRelease, clearStopTimer]);

  useEffect(() => {
    // Space went down with Ctrl and hasn't been released yet
    let isPttSpaceDown = false;

    const handleKeyDown = (e: KeyboardEvent) => {
      if (e.code !== 'Space') return;
      if (e.ctrlKey && !e.repeat) {
        isPttSpaceDown = true;
        setPtt(true);
      }
      // the repeats too, or releasing Space would click the focused button, like End call
      if (isPttSpaceDown) e.preventDefault();
    };

    const handleKeyUp = (e: KeyboardEvent) => {
      if (e.code === 'Space') isPttSpaceDown = false;
      if (e.code === 'Space' || e.key === 'Control') {
        setPtt(false);
      }
    };

    // the keyup goes to another window, so PTT would stay on
    const handleBlur = () => {
      isPttSpaceDown = false;
      setPtt(false);
    };

    window.addEventListener('keydown', handleKeyDown);
    window.addEventListener('keyup', handleKeyUp);
    window.addEventListener('blur', handleBlur);

    return () => {
      window.removeEventListener('keydown', handleKeyDown);
      window.removeEventListener('keyup', handleKeyUp);
      window.removeEventListener('blur', handleBlur);
    };
  }, [setPtt]);

  return { isPttActive, setPtt, resetPtt };
};
