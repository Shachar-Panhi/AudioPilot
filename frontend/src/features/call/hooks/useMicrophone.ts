import { useCallback, useRef } from 'react';
import { MIC_CONSTRAINTS } from '../constants';

const stopTracks = (stream: MediaStream) => stream.getTracks().forEach((track) => track.stop());

export const useMicrophone = () => {
  const streamRef = useRef<MediaStream | null>(null);
  const isWantedRef = useRef<boolean>(false);

  // null if the mic was released while the user was still being asked for access
  const acquireMic = useCallback(async (): Promise<MediaStream | null> => {
    isWantedRef.current = true;
    const stream = await navigator.mediaDevices.getUserMedia({ audio: MIC_CONSTRAINTS });
    if (!isWantedRef.current) {
      stopTracks(stream);
      return null;
    }
    streamRef.current = stream;
    return stream;
  }, []);

  const releaseMic = useCallback(() => {
    isWantedRef.current = false;
    if (streamRef.current) {
      stopTracks(streamRef.current);
      streamRef.current = null;
    }
  }, []);

  return { acquireMic, releaseMic };
};
