import axios from 'axios';

// returns the server's status, 'success' if the call was accepted
export const requestCall = async (
  apiUrl: string,
  sessionId: string,
  targetSessionId: string
): Promise<string | undefined> => {
  const response = await axios.post<{ status?: string }>(`${apiUrl}/api/call`, {
    session_id: sessionId,
    target_session_id: targetSessionId
  });
  return response.data.status;
};

export const requestEndCall = async (apiUrl: string, sessionId: string): Promise<void> => {
  await axios.post(`${apiUrl}/api/end_call`, { session_id: sessionId });
};

// the statuses a user can run into, from backend/src/api/HttpRouter.cpp
const STATUS_TEXTS: Record<string, string> = {
  failed: "that ID isn't connected, or is already in a call.",
  cannot_call_self: "that's your own ID.",
};

export const describeHttpError = (err: unknown): string => {
  if (!axios.isAxiosError(err)) return String(err);
  const status = err.response?.data?.status;
  return STATUS_TEXTS[status] || status || err.message;
};
