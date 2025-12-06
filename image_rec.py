import cv2
import numpy as np
import json
import time
import insightface
from insightface.app import FaceAnalysis

# --- Configuration ---
# 1. !!IMPORTANT!!: Set the path to your video file here
VIDEO_FILE_PATH = "./snl.mp4" 

# 2. Output JSON file name
OUTPUT_JSON_FILE = "person_index.json"

# 3. Frame skipping
FRAME_SKIP = 5 

# 4. Face Comparison Threshold (Cosine Similarity)
# InsightFace uses Cosine Similarity (matches are closer to 1.0).
# 0.5 is a standard threshold. Increase to 0.6+ for stricter matching.
MATCH_THRESHOLD = 0.5
# --- End of Configuration ---

def analyze_video(video_path):
    """
    Analyzes a video file to index unique people and count their occurrences
    using InsightFace.
    """
    
    # --- Initialization ---
    # Initialize InsightFace
    # providers=['CUDAExecutionProvider', 'CPUExecutionProvider'] attempts to use GPU first.
    # If you don't have CUDA/cuDNN installed, it falls back to CPU automatically.
    print("Initializing InsightFace model...")
    app = FaceAnalysis(name='buffalo_l', providers=['CUDAExecutionProvider', 'CPUExecutionProvider'])
    app.prepare(ctx_id=0, det_size=(640, 640))
    
    known_face_encodings = []  # Stores the face embeddings (numpy arrays)
    person_counts = {}         # Stores the frame count for each unique person
    person_counter = 0         # Counter for IDs
    frame_count = 0            # Total frames processed
    
    # Open the video file
    try:
        video_capture = cv2.VideoCapture(video_path)
        if not video_capture.isOpened():
            print(f"Error: Could not open video file at {video_path}")
            return
    except Exception as e:
        print(f"Error opening video file: {e}")
        return

    total_frames = int(video_capture.get(cv2.CAP_PROP_FRAME_COUNT))
    print(f"Starting analysis of '{video_path}'...")
    print(f"Total frames: {total_frames}. Processing 1 in every {FRAME_SKIP} frames.")
    start_time = time.time()
    
    # --- Frame Processing Loop ---
    while video_capture.isOpened():
        ret, frame = video_capture.read()
        
        if not ret:
            break
            
        frame_count += 1
        
        # Skip frames
        if frame_count % FRAME_SKIP != 0:
            continue
            
        # --- Face Analysis ---
        # InsightFace expects BGR images (standard OpenCV format).
        # We can resize for speed, but InsightFace is robust. 
        # If the video is 4K, resizing is recommended. If 1080p, 0.5 or 0.25 is fine.
        small_frame = cv2.resize(frame, (0, 0), fx=0.25, fy=0.25)

        # 1. Detect faces and extract embeddings
        faces = app.get(small_frame)
        
        # Loop through each face found in this frame
        for face in faces:
            # Get the embedding (512-dim vector usually)
            current_embedding = face.embedding
            
            # 2. Compare this face to the list of known faces
            if known_face_encodings:
                # Calculate Cosine Similarity against all known faces
                # Logic: Dot product of normalized vectors
                # (InsightFace embeddings are usually normalized, but we normalize just in case)
                
                # Normalize current embedding
                norm_current = current_embedding / np.linalg.norm(current_embedding)
                
                sims = []
                for known_emb in known_face_encodings:
                    norm_known = known_emb / np.linalg.norm(known_emb)
                    sim = np.dot(norm_current, norm_known)
                    sims.append(sim)
                
                max_sim = np.max(sims)
                best_match_index = np.argmax(sims)
                
                if max_sim > MATCH_THRESHOLD:
                    # It's a match!
                    person_name = f"Person {best_match_index + 1}"
                else:
                    # It's a new person
                    person_counter += 1
                    person_name = f"Person {person_counter}"
                    known_face_encodings.append(current_embedding)
                    person_counts[person_name] = 0
            
            else:
                # First face ever seen
                person_counter += 1
                person_name = f"Person {person_counter}"
                known_face_encodings.append(current_embedding)
                person_counts[person_name] = 0

            # 3. Increment count
            person_counts[person_name] = person_counts.get(person_name, 0) + 1
            
        # Print progress
        processed_frames = frame_count // FRAME_SKIP
        if processed_frames % 20 == 0:
            print(f"  ...Processed {processed_frames} frames. Found {len(person_counts)} unique people.")

    # --- Cleanup ---
    video_capture.release()
    end_time = time.time()
    
    print("\n--- Analysis Complete ---")
    print(f"Total time taken: {end_time - start_time:.2f} seconds")
    print(f"Total unique people found: {len(person_counts)}")
    
    try:
        with open(OUTPUT_JSON_FILE, 'w') as f:
            json.dump(person_counts, f, indent=4)
        print(f"Results saved to '{OUTPUT_JSON_FILE}'")
    except Exception as e:
        print(f"Error saving results: {e}")

if __name__ == "__main__":
    if VIDEO_FILE_PATH == "YOUR_VIDEO_FILE.mp4":
        print("Please update VIDEO_FILE_PATH.")
    else:
        analyze_video(VIDEO_FILE_PATH)