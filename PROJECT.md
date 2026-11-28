============================================================
                  PROJECT REQUIREMENTS
============================================================

[01] NETWORK
------------------------------------------------------------
  - Wi-Fi connectivity.
  - Passwordless Wi-Fi captive portal.
  - Wi-Fi discovery and configuration.
  - mdns for hostname relsolver
  - Persistent network settings.

[02] WEB GUI & API
------------------------------------------------------------
  - Passwordless Web GUI and API.
  - Live camera preview.
  - Camera input selection.
  - PTZ control.
  - Camera and streaming settings.
  - Object detection and tracking controls.
  - Device status and diagnostics.

[03] PAN & TILT
------------------------------------------------------------
  - Two-channel RC servo control.
  - Independent PAN and TILT axes.
  - Manual and automatic camera positioning.
  - Configurable movement limits.
  - Configurable movement speed.
  - Servo calibration. Optionaly Video based calibration.

[04] CAMERA CONTROLS
------------------------------------------------------------
  - Zoom control.
  - Visible light control.
  - Infrared light control.
  - Configurable camera parameters.

[05] VIDEO STREAMING
------------------------------------------------------------
  - Low-latency UDP video streaming.
  - FFmpeg-compatible video stream.
  - Optimized frame processing.
  - Configurable resolution, FPS and quality.
  - Configurable streaming destination.
  - Minimized buffering and processing overhead.
  - Stream performance monitoring.

[06] OBJECT RECOGNITION
------------------------------------------------------------
  - Real-time object detection.
  - Object classification and tagging.
  - Bounding box visualization.
  - Unique object identifiers.
  - Configurable detection parameters.
  - Object selection through Web GUI and API.

[07] OBJECT TRACKING
------------------------------------------------------------
  - Tracking of selected objects.
  - Object movement estimation.
  - Movement prediction for camera positioning.
  - Automatic and manual camera tracking.
  - Configurable tracking response.
  - Configurable tracking delay.
  - Manual and automatic image capture.
  - Configurable image capture delay.
  - Tracking loss detection.

[08] CAMERA INPUTS
------------------------------------------------------------
  - CAMERA0 input.
  - CAMERA1 input.
  - USB camera input.
  - Selectable active camera input.
  - Camera availability detection.
  - Independent camera configuration.

[09] CAMERA STITCHING                     [OPTIONAL]
------------------------------------------------------------
  - Multiple camera input processing.
  - Combined camera image.
  - Configurable image alignment.
  - Selectable single or combined camera view.

[10] CONFIGURATION
------------------------------------------------------------
  - Persistent device settings.
  - Runtime configuration through Web GUI and API.
  - Default configuration restoration.
  - Configuration validation.

[11] SYSTEM STATUS
------------------------------------------------------------
  - Camera status.
  - Network status.
  - Streaming status.
  - Servo status.
  - Object recognition status.
  - Tracking status.
  - Memory and processing utilization.
  - Error reporting.

[12] GENERAL REQUIREMENTS
------------------------------------------------------------
  - Modular architecture.
  - Multi Core usage
  - Non-blocking operation.
  - Low processing overhead.
  - Efficient memory management.
  - Independent functional components.
  - KISS, etc
  - Consistent Web GUI and API functionality.
  - Graceful error handling.
  - Documentation maintained alongside implementation.

============================================================
                     END OF REQUIREMENTS
============================================================