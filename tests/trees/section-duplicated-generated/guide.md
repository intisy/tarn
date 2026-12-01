# Guide

How the engine keeps time.

## Timers

The engine never reads the wall clock. Each plugin asks for a timer by its delay, the host keeps one queue ordered by the moment each timer is due, and the loop sleeps until the first one falls due.
