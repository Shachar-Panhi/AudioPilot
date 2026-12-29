import { useState, useRef, useCallback, useEffect } from 'react';
import type { EffectState, LogMessage, MessageType } from '../../types';
import { describeHttpError, requestCall, requestEndCall } from './api/callApi';
import { useControlChannel } from './hooks/useControlChannel';
import { useMicrophone } from './hooks/useMicrophone';
import { usePushToTalk } from './hooks/usePushToTalk';
import { useSignaling } from './hooks/useSignaling';
import { clearToasts, hideWorkingToast, showToast, showWorkingToast, type ToastKind } from './toasts';
import { createPeerConnection, type PeerConnection } from './webrtc/peerConnection';

const NO_EFFECTS: EffectState = { agc: null, pitch: null, mixing: null };

export const useCallSession = (wsUrl: string, apiUrl: string) => {
  const [messages, setMessages] = useState<LogMessage[]>([]);
  const [sessionId, setSessionId] = useState<string>('');
  const [isInCall, setIsInCall] = useState<boolean>(false);
  const [effects, setEffects] = useState<EffectState>(NO_EFFECTS);
  
  const isMountedRef = useRef<boolean>(true);
  const messageIdRef = useRef<number>(0);
  const sessionIdRef = useRef<string>('');
  const isInCallRef = useRef<boolean>(false);
  const peerRef = useRef<PeerConnection | null>(null);
  const micPromiseRef = useRef<Promise<void> | null>(null);
  const remoteAudioRef = useRef<HTMLAudioElement | null>(null);

  // results and errors show up as a toast too
  const appendLog = useCallback((text: string, type: MessageType, toastKind?: ToastKind) => {
    if (!isMountedRef.current) return;
    const message = { id: messageIdRef.current++, text, type };
    setMessages((prev) => [...prev, message]);
    if (type === 'received' || type === 'error') showToast(text, toastKind ?? type);
  }, []);

  const { isConnected, isConnecting, openSignaling, closeSignaling, sendSignal } = useSignaling(wsUrl, appendLog);
  const { isMuted, isMutedRef, toggleMute, setRecordingPtt, acquireMic, releaseMic, openMicMeter } = useMicrophone();
  const { attachControlChannel, detachControlChannel, sendControlPacket } = useControlChannel(appendLog, setEffects);

  const handleRecording = useCallback((isRecording: boolean) => {
    setRecordingPtt(isRecording);
    if (isRecording) hideWorkingToast();
  }, [setRecordingPtt]);

  const { isPttActive, setPtt, resetPtt } = usePushToTalk(isInCallRef, isMutedRef, sendControlPacket, handleRecording, showWorkingToast, appendLog);

  const cleanupCall = useCallback(() => {
    releaseMic();
    detachControlChannel();
    if (peerRef.current) {
      peerRef.current.close();
      peerRef.current = null;
    }
    if (remoteAudioRef.current) {
      remoteAudioRef.current.srcObject = null;
    }
    micPromiseRef.current = null;
    resetPtt();
    if (isMountedRef.current) {
      setIsInCall(false);
      setEffects(NO_EFFECTS);
      isInCallRef.current = false;
    }
  }, [releaseMic, detachControlChannel, resetPtt]);

  useEffect(() => {
    isMountedRef.current = true;
    remoteAudioRef.current = new Audio();
    remoteAudioRef.current.autoplay = true;

    return () => {
      isMountedRef.current = false;
      if (remoteAudioRef.current) {
        remoteAudioRef.current.srcObject = null;
        remoteAudioRef.current = null;
      }
      closeSignaling();
      cleanupCall();
    };
  }, [closeSignaling, cleanupCall]);

  // called on the match and again on the offer, which has to wait for the mic. the call may have ended by the
  // time it returns, so compare the result with peerRef
  const initCall = useCallback(async (): Promise<PeerConnection> => {
    const currentPeer = peerRef.current;
    if (currentPeer) {
      await micPromiseRef.current;
      return currentPeer;
    }

    const peer = createPeerConnection({
      onIceCandidate: ({ candidate, sdpMid }) => {
        sendSignal({ session_id: sessionIdRef.current, candidate, sdpMid });
      },
      onRemoteStream: (stream) => {
        appendLog('Received remote media track from partner.', 'system');
        if (remoteAudioRef.current) {
          remoteAudioRef.current.srcObject = stream;
        }
      },
      onDataChannel: attachControlChannel,
    });
    peerRef.current = peer;

    appendLog('Requesting microphone access...', 'system');
    micPromiseRef.current = acquireMic().then((stream) => {
      if (!stream) return;
      peer.addStream(stream);
      appendLog('Microphone access granted.', 'system');
    }).catch((err) => {
      if (peerRef.current !== peer) return;
      appendLog(`Failed to access microphone: ${err}`, 'system');
      appendLog("Can't use your microphone. Your partner can't hear you.", 'error', 'noMic');
    });
    await micPromiseRef.current;
    return peer;
  }, [appendLog, sendSignal, acquireMic, attachControlChannel]);

  const handleMatch = useCallback(async (status: string) => {
    setIsInCall(true);
    isInCallRef.current = true;
    clearToasts();
    appendLog(`Partner matched! Status: ${status}. Waiting for WebRTC initialization...`, 'system');
    await initCall();
  }, [appendLog, initCall]);

  const handleOffer = useCallback(async (offerSdp: string) => {
    appendLog('Received WebRTC offer, generating answer...', 'system');
    const peer = await initCall();
    if (peerRef.current !== peer) return;

    try {
      const sdp = await peer.acceptOffer(offerSdp);
      if (peerRef.current !== peer) return;
      sendSignal({ session_id: sessionIdRef.current, sdp });
    } catch (err) {
      // hanging up closes the connection, which makes this fail too
      if (peerRef.current === peer) throw err;
    }
  }, [appendLog, initCall, sendSignal]);

  const connectToServer = useCallback(() => {
    clearToasts();
    openSignaling({
      onSessionId: (id) => {
        sessionIdRef.current = id;
        setSessionId(id);
        appendLog(`Received session ID: ${id}`, 'system');
      },
      onMatch: handleMatch,
      onDisconnect: (status) => {
        cleanupCall();
        clearToasts();
        if (status === 'partner_disconnected') {
          appendLog('Your partner left the call.', 'received', 'left');
        } else {
          appendLog(`Call disconnected by server. Status: ${status}.`, 'system');
        }
      },
      onOffer: handleOffer,
      onIceCandidate: async (candidate) => {
        await peerRef.current?.addIceCandidate(candidate);
      },
      onClose: () => {
        sessionIdRef.current = '';
        setSessionId('');
        cleanupCall();
        clearToasts();
      },
    });
  }, [openSignaling, appendLog, cleanupCall, handleMatch, handleOffer]);

  useEffect(() => {
    connectToServer();
  }, [connectToServer]);

  // no cleanup if it fails: a refused call never started, and someone else's call may have connected meanwhile
  const connectToPeer = useCallback(async (targetId: string) => {
    if (!isInCall && sessionIdRef.current) {
      clearToasts();
      appendLog(`Dialing session ID: ${targetId}...`, 'sent');
      try {
        const status = await requestCall(apiUrl, sessionIdRef.current, targetId);
        
        if (status !== 'success') {
          appendLog(`Call failed: ${status || 'unknown error'}`, 'error');
        }
      } catch (err: unknown) {
        appendLog(`Call failed: ${describeHttpError(err)}`, 'error');
      }
    }
  }, [isInCall, apiUrl, appendLog]);

  const stopCall = useCallback(async () => {
    const endedPeer = peerRef.current;
    if (sessionIdRef.current) {
      try {
        await requestEndCall(apiUrl, sessionIdRef.current);
      } catch (err: unknown) {
        appendLog(`Failed to send end call request: ${describeHttpError(err)}`, 'error');
      }
    }
    // the server also ends the call over the WebSocket, so a new one may have started already
    if (peerRef.current && peerRef.current !== endedPeer) return;
    cleanupCall();
    appendLog('Microphone access released and call ended.', 'system');
  }, [apiUrl, appendLog, cleanupCall]);

  return { messages, isConnected, isConnecting, sessionId, isInCall, isPttActive, isMuted, effects, connectToServer, stopCall, connectToPeer, setPtt, toggleMute, openMicMeter };
};
