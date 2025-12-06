import sys
import os
import whisper
import time
#import mysql.connector
#from datetime import datetime


def main():
    # Check for receiving file path arg
    if len(sys.argv) != 2:
        print("Error: no file path provided")
        sys.exit(1)

    input_file_path = sys.argv[1]

    # Check if file exists
    if not os.path.exists(input_file_path):
        print(f"Error: file not found at `{input_file_path}`")
        sys.exit(1)

    try:
        model = whisper.load_model("base.en")
    except Exception as e:
        print("Error loading whisper model")
        print("Check that openai-whisper is installed")
        sys.exit(1)

    start_time = time.time()

    try:
        result = model.transcribe(input_file_path, fp16=False)
        transcript_text = result["text"]
    except Exception as e:
        print(f"Error during transcription: {e}")
        print("Check that ffmpeg is installed an accessible in your system's PATH")
        sys.exit(1)

    end_time = time.time()
    processing_time = end_time - start_time
    print(f"\nTranscription complete in {processing_time:.2f} seconds.")
    base_name = os.path.splitext(input_file_path)[0]
    output_file_path = base_name + ".txt"
    try:
        with open(output_file_path, "w", encoding="utf-8") as f:
            f.write(transcript_text)
            print(f"\nTranscript saved to: {output_file_path}")
    except Exception as e:
        print(f"Error writing output file: {e}")
        sys.exit(1)


if __name__ == "__main__":
    main()