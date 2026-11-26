# Spinning-Bahar

A zero-dependency 3D spinning ASCII renderer written in C++17 that extrudes bitmap typography into a 3D voxel surface and animates it directly in the terminal.

                                        ##**                                            ##
               #                    ##***                  !######*        -####* --##
        #########!*,                ##**#########*       #########*  !     --########~
        ####~~~##****  ######**!    ##**#########*       #####~~~~####     --######## 
        ##**** ##**** #########**!  #####~~~~~###*       !############*     -####~~~~ 
        ########~****   ~!!!###***  #####**   ###*       #############*     -####*    
       ##########***, #########*** ###***     ###**   ########~~~~-####     --####    
       ###***,###***######~~###*** ###***     ###**   #################     --####    
       ##########***###########*** ###***     ###**    ~~##############     --####    
       ########***    #########*** ###***     ###**      #############*      -~~~~    

## Features

- **3D Voxel Extrusion:** Converts a 5x7 glyph bitmap into a 3D surface point cloud with outward-facing unit normals and culled internal faces.
- **Z-Buffer Occlusion:** Tracks inverse depth (`1 / z`) per terminal cell so front surfaces cleanly occlude back faces during rotation.
- **Lambertian Shading:** Computes dot-product luminance against a directional light source and maps intensity across `.,-~:;=!*#$@`.
- **Aspect-Ratio Compensation:** Scales vertical projection (`projY`) relative to horizontal projection (`projX`) to match ~2:1 monospace character cells.
- **Flicker-Free Rendering:** Buffers each full frame in memory and flushes via ANSI cursor-home escape sequences (`\x1b[H`).

## Build & Run

Using `make`:

    make run

Or directly with `g++`:

    g++ -std=c++17 -O2 Spinning-Bahar.cpp -o spinning_bahar
    ./spinning_bahar

Press `Ctrl+C` to exit and restore the terminal cursor.
