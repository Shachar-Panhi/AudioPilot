import { useState, useRef, useCallback, useEffect } from 'react';
import type { EffectState, LogMessage, MessageType } from '../../types';
import { describeHttpError, requestCall, requestEndCall } from './api/callApi';
import { useControlChannel } from './hooks/useControlChannel';
import { useMicrophone } from './hooks/useMicrophone';
import { usePushToTalk } from './hooks/usePushToTalk';
import { useSignaling } from './hooks/useSignaling';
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

  const appendLog = useCallback((text: string, type: MessageType) => {
    if (!isMountedRef.current) return;
    setMessages((prev) => [
      ...prev,
      { id: messageIdRef.current++, text, type },
    ]);
  }, []);

  const { isConnected, openSignaling, closeSignaling, sendSignal } = useSignaling(wsUrl, appendLog);
  const { acquireMic, releaseMic } = useMicrophone();
  const { attachControlChannel, detachControlChannel, sendControlPacket } = useControlChannel(appendLog, setEffects);
  const { isPttActive, resetPtt } = usePushToTalk(isInCallRef, sendControlPacket, appendLog);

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

  // called on the match and again on the offer, which has to wait for the mic
  const initCall = useCallback(async () => {
    if (peerRef.current) {
      await micPromiseRef.current;
      return;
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
      appendLog(`Failed to access microphone: ${err}`, 'system');
    });
    await micPromiseRef.current;
  }, [appendLog, sendSignal, acquireMic, attachControlChannel]);

  const handleMatch = useCallback(async (status: string) => {
    setIsInCall(true);
    isInCallRef.current = true;
    appendLog(`Partner matched! Status: ${status}. Waiting for WebRTC initialization...`, 'system');
    await initCall();
  }, [appendLog, initCall]);

  const handleOffer = useCallback(async (offerSdp: string) => {
    appendLog('Received WebRTC offer, generating answer...', 'system');
    await initCall();

    if (!peerRef.current) {
      appendLog('PeerConnection not available to handle offer.', 'system');
      return;
    }
    const sdp = await peerRef.current.acceptOffer(offerSdp);
    sendSignal({ session_id: sessionIdRef.current, sdp });
  }, [appendLog, initCall, sendSignal]);

  const connectToServer = useCallback(() => {
    openSignaling({
      onSessionId: (id) => {
        sessionIdRef.current = id;
        setSessionId(id);
        appendLog(`Received session ID: ${id}`, 'system');
      },
      onMatch: handleMatch,
      onDisconnect: (status) => {
        cleanupCall();
        appendLog(`Call disconnected by server. Status: ${status}.`, 'system');
      },
      onOffer: handleOffer,
      onIceCandidate: async (candidate) => {
        await peerRef.current?.addIceCandidate(candidate);
      },
      onClose: () => {
        setSessionId('');
        cleanupCall();
      },
    });
  }, [openSignaling, appendLog, cleanupCall, handleMatch, handleOffer]);

  const connectToPeer = useCallback(async (targetId: string) => {
    if (!isInCall && sessionIdRef.current) {
      appendLog(`Dialing session ID: ${targetId}...`, 'sent');
      try {
        const status = await requestCall(apiUrl, sessionIdRef.current, targetId);
        
        if (status !== 'success') {
          appendLog(`Call failed: ${status || 'unknown error'}`, 'system');
          cleanupCall();
        }
      } catch (err: unknown) {
        appendLog(`Call request failed: ${describeHttpError(err)}`, 'system');
        cleanupCall();
      }
    }
  }, [isInCall, apiUrl, appendLog, cleanupCall]);

  const stopCall = useCallback(async () => {
    if (sessionIdRef.current) {
      try {
        await requestEndCall(apiUrl, sessionIdRef.current);
      } catch (err: unknown) {
        appendLog(`Failed to send end call request: ${describeHttpError(err)}`, 'system');
      }
    }
    cleanupCall();
    appendLog('Microphone access released and call ended.', 'system');
  }, [apiUrl, appendLog, cleanupCall]);

  return { messages, isConnected, sessionId, isInCall, isPttActive, effects, connectToServer, stopCall, connectToPeer };
};
