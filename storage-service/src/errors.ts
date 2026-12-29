import type { ErrorRequestHandler } from 'express';
import { z } from 'zod';

// for a request about something that was never saved
export class NotFoundError extends Error {}

// Postgres errors that mean the row broke a rule of its table, like an ID that's already used
const isConstraintError = (error: unknown): boolean => {
  const cause = error instanceof Error ? error.cause : undefined;
  return cause instanceof Error && 'code' in cause && String(cause.code).startsWith('23');
};

// set by express.json(), e.g. for a body that isn't JSON
const isBodyError = (error: unknown): boolean =>
  error instanceof Error && 'status' in error && error.status === 400;

// every error of an endpoint ends up here. Express needs all 4 parameters to know it's an error handler
export const handleError: ErrorRequestHandler = (error, req, res, _next) => {
  if (error instanceof z.ZodError) {
    console.error(`${req.path}: invalid body\n${z.prettifyError(error)}`);
    res.status(400).json({ status: 'invalid_body' });
  } else if (isBodyError(error)) {
    console.error(`${req.path}: invalid body: ${error.message}`);
    res.status(400).json({ status: 'invalid_body' });
  } else if (error instanceof NotFoundError) {
    console.error(`${req.path}: ${error.message}`);
    res.status(404).json({ status: 'not_found' });
  } else if (isConstraintError(error)) {
    console.error(`${req.path}: rejected by the database: ${error.cause.message}`);
    res.status(409).json({ status: 'rejected' });
  } else {
    console.error(`${req.path}:`, error);
    res.status(500).json({ status: 'failed' });
  }
};
