from time import strftime


class DisplayError(Exception):
    def __init__(self, message):
        super().__init__(message)
        self.message = message
        self.type_error = self.__class__.__name__
        self.time = strftime("%H:%M:%S")

    def __str__(self):
        return f"[{self.time}][ERROR]: {self.type_error}: {self.message}"


class MotorError(DisplayError):
    pass


class CameraError(DisplayError):
    pass


class ErrorWithDetection(DisplayError):
    pass


class ErrorWithParsing(DisplayError):
    pass


class ErrorWithConfig(DisplayError):
    pass


class ErrorWithFaceDetection(ErrorWithDetection):
    """Raised when face detection fails."""
    pass


class NoDefaultArgument(ErrorWithParsing):
    pass


class InvalidValues(ErrorWithParsing):
    pass
