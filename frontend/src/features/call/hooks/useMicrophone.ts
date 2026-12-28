import { useCallback, useRef, useState } from 'react';
import { MIC_CONSTRAINTS } from '../constants';

const stopTracks = (stream: MediaStream) => stream.getTracks().forEach((track) => track.stop());

export const useMicrophone = () => {
  const streamRef = useRef<MediaStream | null>(null);
  const requestIdRef = useRef<number>(0);
  const [isMuted, setIsMuted] = useState<boolean>(false);
  const isMutedRef = useRef<boolean>(false);
  const isRecordingPttRef = useRef<boolean>(false);

  // voice commands work while muted: the partner gets silence during PTT anyway
  const updateTracks = useCallback(() => {
    streamRef.current?.getTracks().forEach((track) => {
      track.enabled = !isMutedRef.current || isRecordingPttRef.current;
    });
  }, []);

  const toggleMute = useCallback(() => {
    isMutedRef.current = !isMutedRef.current;
    setIsMuted(isMutedRef.current);
    updateTracks();
  }, [updateTracks]);

  const setRecordingPtt = useCallback((isRecording: boolean) => {
    isRecordingPttRef.current = isRecording;
    updateTracks();
  }, [updateTracks]);

  // null if the mic was released while the user was still being asked for access
  const acquireMic = useCallback(async (): Promise<MediaStream | null> => {
    const requestId = ++requestIdRef.current;
    const stream = await navigator.mediaDevices.getUserMedia({ audio: MIC_CONSTRAINTS });
    // a number, not a flag: the next call may already be asking for the mic too
    if (requestId !== requestIdRef.current) {
      stopTracks(stream);
      return null;
    }
    streamRef.current = stream;
    // the user may have muted while still being asked for access
    updateTracks();
    return stream;
  }, [updateTracks]);

  const releaseMic = useCallback(() => {
    requestIdRef.current++;
    if (streamRef.current) {
      stopTracks(streamRef.current);
      streamRef.current = null;
    }
    // every call starts unmuted
    isMutedRef.current = false;
    setIsMuted(false);
  }, []);

  return { isMuted, isMutedRef, toggleMute, setRecordingPtt, acquireMic, releaseMic };
};
