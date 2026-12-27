import { useCallback, useRef } from 'react';
import { MIC_CONSTRAINTS } from '../constants';

const stopTracks = (stream: MediaStream) => stream.getTracks().forEach((track) => track.stop());

export const useMicrophone = () => {
  const streamRef = useRef<MediaStream | null>(null);
  const requestIdRef = useRef<number>(0);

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
    return stream;
  }, []);

  const releaseMic = useCallback(() => {
    requestIdRef.current++;
    if (streamRef.current) {
      stopTracks(streamRef.current);
      streamRef.current = null;
    }
  }, []);

  return { acquireMic, releaseMic };
};
