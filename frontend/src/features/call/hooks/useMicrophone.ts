import { useCallback, useRef, useState } from 'react';
import type { MicMeter } from '../../../types';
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

  // null if there's no mic, or the browser can't measure it
  const openMicMeter = useCallback((): MicMeter | null => {
    if (!streamRef.current) return null;
    const context = new AudioContext();
    try {
      const analyser = new AnalyserNode(context, { fftSize: 4096 });
      context.createMediaStreamSource(streamRef.current).connect(analyser);
      const samples = new Float32Array(analyser.fftSize);
      return {
        readLevel: () => {
          analyser.getFloatTimeDomainData(samples);
          return Math.sqrt(samples.reduce((sum, sample) => sum + sample * sample, 0) / samples.length);
        },
        close: () => void context.close(),
      };
    } catch {
      // Firefox refuses a mic whose sample rate isn't the context's
      void context.close();
      return null;
    }
  }, []);

  return { isMuted, isMutedRef, toggleMute, setRecordingPtt, acquireMic, releaseMic, openMicMeter };
};
